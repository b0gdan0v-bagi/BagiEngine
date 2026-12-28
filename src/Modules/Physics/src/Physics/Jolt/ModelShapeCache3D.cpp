#include "ModelShapeCache3D.h"

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Core/StreamIn.h>
#include <Jolt/Core/StreamOut.h>
#include <Jolt/Geometry/IndexedTriangle.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
// clang-format on
#include <BECore/Model/GltfCollision.h>
#include <BECore/Model/GltfImport.h>
#include <BECore/UI/UITidyMessage.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Jolt/JoltRuntime.h>
#include <Physics/Jolt/ModelShapeSource3D.h>
#include <bit>
#include <cmath>

namespace BECore {

    namespace {

        /// Writes the binary state of a shape to the end of a byte vector
        class BlobWriter final : public JPH::StreamOut {
        public:
            explicit BlobWriter(Vector<uint8_t>& blob) : _blob(blob) {}

            void WriteBytes(const void* data, size_t size) override {
                const size_t offset = _blob.size();
                _blob.resize(offset + size);
                std::memcpy(_blob.data() + offset, data, size);
            }

            bool IsFailed() const override {
                return false;
            }

        private:
            Vector<uint8_t>& _blob;
        };

        /// Reads the binary state of a shape from a byte vector
        class BlobReader final : public JPH::StreamIn {
        public:
            explicit BlobReader(const Vector<uint8_t>& blob) : _blob(blob) {}

            void ReadBytes(void* data, size_t size) override {
                if (size > _blob.size() - _offset) {
                    _failed = true;
                    return;
                }
                std::memcpy(data, _blob.data() + _offset, size);
                _offset += size;
            }

            /// Like a stream's eofbit: set by a read past the end, not by having read everything (Jolt checks it after the last read)
            bool IsEOF() const override {
                return _failed;
            }

            bool IsFailed() const override {
                return _failed;
            }

        private:
            const Vector<uint8_t>& _blob;
            size_t _offset = 0;
            bool _failed = false;
        };

        /// @p value in the model's unit scaled to metres, in Jolt's math
        JPH::Float3 ScaleToMetres(const JPH::Float3& value, float metresPerUnit) {
            JPH::Float3 stored;
            (JPH::Vec3(value) * metresPerUnit).StoreFloat3(&stored);
            return stored;
        }

        bool IsReachable(const JPH::Float3& value) {
            return std::abs(value.x) <= PhysicsLimits::kMaxMetres && std::abs(value.y) <= PhysicsLimits::kMaxMetres && std::abs(value.z) <= PhysicsLimits::kMaxMetres;
        }

        String FarVertex(StringView subject) {
            return Format("a vertex of {} is not a number or is farther than {} m from its origin", subject, PhysicsLimits::kMaxMetres);
        }

        /// What a message calls the model or one collision part of it
        String PartSubject(PoolString node) {
            return Format("the collision part '{}'", UIText::Excerpt(node.ToStringView()));
        }

        /// What Jolt made of @p settings; null with the message in @p error, which calls the shape @p name
        JPH::Ref<JPH::Shape> Built(const JPH::ShapeSettings& settings, StringView name, String& error) {
            const JPH::ShapeSettings::ShapeResult result = settings.Create();
            if (result.HasError()) {
                error = Format("Jolt cannot build the {}: {}", name, result.GetError().c_str());
                return {};
            }
            return result.Get();
        }

        /// The hull of @p points scaled by @p metresPerUnit; null with the message in @p error, which says whose points they are by @p subject
        JPH::Ref<JPH::Shape> CookHull(const Vector<JPH::Float3>& points, float metresPerUnit, StringView subject, StringView name, String& error) {
            if (points.empty()) {
                error = Format("{} has no vertices to build a hull from", subject);
                return {};
            }
            JPH::Array<JPH::Vec3> scaled;
            scaled.reserve(points.size());
            for (const JPH::Float3& point : points) {
                const JPH::Float3 metres = ScaleToMetres(point, metresPerUnit);
                if (!IsReachable(metres)) {
                    error = FarVertex(subject);
                    return {};
                }
                scaled.push_back(JPH::Vec3(metres));
            }
            JPH::Ref<JPH::Shape> shape = Built(JPH::ConvexHullShapeSettings(scaled, PhysicsLimits::kHullConvexRadiusMetres), name, error);
            if (shape != nullptr && shape->GetInnerRadius() < PhysicsLimits::kMinHullInnerRadiusMetres) {
                error = Format("the {} has no volume: the largest ball inside it has a radius of {} m, and the least held is {} m", name, shape->GetInnerRadius(),
                               PhysicsLimits::kMinHullInnerRadiusMetres);
                return {};
            }
            return shape;
        }

        JPH::Ref<JPH::Shape> CookMesh(const ModelData& model, float metresPerUnit, String& error) {
            ModelTriangles3D triangles;
            AppendModelTriangles3D(model, triangles);
            if (triangles.indices.empty()) {
                error = "the model has no triangles to build a mesh from";
                return {};
            }
            JPH::VertexList vertices;
            vertices.reserve(triangles.vertices.size());
            for (const JPH::Float3& vertex : triangles.vertices) {
                const JPH::Float3 metres = ScaleToMetres(vertex, metresPerUnit);
                if (!IsReachable(metres)) {
                    error = FarVertex("the model");
                    return {};
                }
                vertices.push_back(metres);
            }
            JPH::IndexedTriangleList list;
            list.reserve(triangles.indices.size() / 3);
            for (size_t corner = 0; corner + 2 < triangles.indices.size(); corner += 3) {
                list.push_back(JPH::IndexedTriangle(triangles.indices[corner], triangles.indices[corner + 1], triangles.indices[corner + 2], 0));
            }
            return Built(JPH::MeshShapeSettings(std::move(vertices), std::move(list)), "mesh", error);
        }

        /// The cooked leaves of @p model scaled by @p metresPerUnit: one, or a hull per collision part; none with the message of why not in @p error
        Vector<JPH::Ref<JPH::Shape>> Cook(const ModelData& model, ModelShapeKind3D kind, float metresPerUnit, String& error) {
            Vector<JPH::Ref<JPH::Shape>> leaves;
            const auto add = [&](JPH::Ref<JPH::Shape> shape) {
                if (shape != nullptr) {
                    leaves.push_back(std::move(shape));
                }
                return error.empty();
            };
            // Before anything is copied: many nodes may name one large mesh
            const ModelPlacedGeometry placed = CountPlacedGeometry(model);
            if (kind == ModelShapeKind3D::Mesh) {
                if (placed.drawn.vertices > kMaxPlacedVertices || placed.drawn.indices > kMaxPlacedIndices) {
                    error = Format("the model places more than {} vertices or {} indices, too many for a mesh", kMaxPlacedVertices, kMaxPlacedIndices);
                    return leaves;
                }
                add(CookMesh(model, metresPerUnit, error));
                return leaves;
            }
            const PlacedGeometry& hulled = placed.collisionParts > 0 ? placed.collision : placed.drawn;
            if (hulled.vertices > kMaxPlacedVertices) {
                error = Format("the model places more than {} vertices, too many for a hull", kMaxPlacedVertices);
                return leaves;
            }
            const Vector<ModelPart3D> parts = CollectModelParts3D(model);
            if (parts.empty()) {
                Vector<JPH::Float3> points;
                AppendModelPoints3D(model, points);
                add(CookHull(points, metresPerUnit, "the model", "hull", error));
                return leaves;
            }
            for (const ModelPart3D& part : parts) {
                const String subject = PartSubject(part.node);
                const String name = Format("hull of {}", subject);
                if (!add(CookHull(part.points, metresPerUnit, subject, name, error))) {
                    leaves.clear();
                    break;
                }
            }
            return leaves;
        }

        /// A leaf made anew from @p blob
        ModelShapeCache3D::Result Restore(const Vector<uint8_t>& blob) {
            BlobReader reader(blob);
            JPH::Shape::ShapeResult restored = JPH::Shape::sRestoreFromBinaryState(reader);
            if (restored.HasError()) {
                return std::unexpected(Format("Jolt cannot restore the cooked shape: {}", restored.GetError().c_str()));
            }
            return restored.Get();
        }

    }  // namespace

    ModelShapeCache3D::Result ModelShapeCache3D::Find(const IntrusivePtr<ModelResource>& model, ModelShapeKind3D kind, float metresPerUnit, FunctionRef<void(JPH::Shape&)> dress) {
        if (!model) {
            return std::unexpected(String("there is no model"));
        }
        JoltRuntime::EnsureTypes();
        const uint32_t scaleBits = std::bit_cast<uint32_t>(metresPerUnit);
        Entry* entry = nullptr;
        for (Entry& candidate : _entries) {
            if (candidate.model == model && candidate.kind == kind && candidate.scaleBits == scaleBits) {
                entry = &candidate;
                break;
            }
        }
        if (entry == nullptr) {
            Entry made;
            made.model = model;
            made.kind = kind;
            made.scaleBits = scaleBits;
            for (const JPH::Ref<JPH::Shape>& leaf : Cook(model->GetData(), kind, metresPerUnit, made.error)) {
                BlobWriter writer(made.blobs.emplace_back());
                leaf->SaveBinaryState(writer);
            }
            ++_cookCount;
            _entries.push_back(std::move(made));
            entry = &_entries.back();
        }
        entry->used = true;
        if (!entry->error.empty()) {
            return std::unexpected(entry->error);
        }
        if (entry->blobs.size() == 1) {
            Result leaf = Restore(entry->blobs.front());
            if (leaf) {
                dress(**leaf);
            }
            return leaf;
        }
        JPH::StaticCompoundShapeSettings compound;
        for (const Vector<uint8_t>& blob : entry->blobs) {
            Result leaf = Restore(blob);
            if (!leaf) {
                return leaf;
            }
            dress(**leaf);
            compound.AddShape(JPH::Vec3::sZero(), JPH::Quat::sIdentity(), leaf->GetPtr());
        }
        String error;
        const JPH::Ref<JPH::Shape> joined = Built(compound, "compound of the collision parts", error);
        if (joined == nullptr) {
            return std::unexpected(std::move(error));
        }
        return joined;
    }

    void ModelShapeCache3D::Keep(const ModelResource& model, float metresPerUnit) {
        const uint32_t scaleBits = std::bit_cast<uint32_t>(metresPerUnit);
        for (Entry& entry : _entries) {
            if (entry.model.Get() == &model && entry.scaleBits == scaleBits) {
                entry.used = true;
            }
        }
    }

    void ModelShapeCache3D::Prune() {
        size_t kept = 0;
        for (size_t index = 0; index < _entries.size(); ++index) {
            if (!_entries[index].used) {
                continue;
            }
            _entries[index].used = false;
            if (kept != index) {
                _entries[kept] = std::move(_entries[index]);
            }
            ++kept;
        }
        _entries.resize(kept);
    }

}  // namespace BECore
