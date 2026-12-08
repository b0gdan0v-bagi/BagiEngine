#include "ModelPickBounds.h"

namespace BECore {

    namespace {

        /// How many joints a ModelSkinInfluence can name
        constexpr size_t kJointIndices = size_t{std::numeric_limits<uint8_t>::max()} + 1;

        void Extend(ModelBounds& bounds, const Vec3& point) {
            bounds.min = {std::min(bounds.min.x, point.x), std::min(bounds.min.y, point.y), std::min(bounds.min.z, point.z)};
            bounds.max = {std::max(bounds.max.x, point.x), std::max(bounds.max.y, point.y), std::max(bounds.max.z, point.z)};
        }

        ModelPrimitiveBounds ComputePrimitiveBounds(const ModelPrimitive& primitive) {
            ModelPrimitiveBounds result;
            const Vector<Vertex3D>& vertices = primitive.mesh.vertices;
            if (vertices.empty()) {
                return result;
            }
            result.rest = {vertices.front().position, vertices.front().position};
            Array<uint16_t, kJointIndices> slots{};  // 1 + the place of a joint in result.joints, 0 for a joint not seen
            for (size_t i = 0; i < vertices.size(); ++i) {
                const Vec3& position = vertices[i].position;
                Extend(result.rest, position);
                if (primitive.influences.empty()) {
                    continue;
                }
                const ModelSkinInfluence& influence = primitive.influences[i];
                for (size_t k = 0; k < kInfluencesPerVertex; ++k) {
                    if (!(influence.weights[k] > 0.0f)) {
                        continue;
                    }
                    uint16_t& slot = slots[influence.joints[k]];
                    if (slot == 0) {
                        result.joints.push_back({influence.joints[k], {position, position}});
                        slot = static_cast<uint16_t>(result.joints.size());
                    }
                    Extend(result.joints[slot - 1].bounds, position);
                }
            }
            return result;
        }

    }  // namespace

    ModelMeshBounds ComputeMeshBounds(const ModelData& model) {
        ModelMeshBounds result(model.meshes.size());
        for (size_t mesh = 0; mesh < model.meshes.size(); ++mesh) {
            result[mesh].reserve(model.meshes[mesh].primitives.size());
            for (const ModelPrimitive& primitive : model.meshes[mesh].primitives) {
                result[mesh].push_back(ComputePrimitiveBounds(primitive));
            }
        }
        return result;
    }

    void VisitPosedBounds(const ModelData& model, const ModelMeshBounds& bounds, Span<const Mat4> world, Span<const Vector<Mat4>> palettes,
                          FunctionRef<void(const Mat4& matrix, const ModelBounds& bounds)> visit) {
        for (size_t i = 0; i < model.nodes.size(); ++i) {
            const ModelNode& node = model.nodes[i];
            if (!node.mesh) {
                continue;
            }
            const Vector<ModelPrimitive>& primitives = model.meshes[*node.mesh].primitives;
            for (size_t p = 0; p < primitives.size(); ++p) {
                if (primitives[p].mesh.vertices.empty() || primitives[p].mesh.indices.empty()) {
                    continue;
                }
                const ModelPrimitiveBounds& primitive = bounds[*node.mesh][p];
                if (node.skin && !primitives[p].influences.empty()) {
                    const Vector<Mat4>& palette = palettes[*node.skin];
                    for (const ModelJointBounds& joint : primitive.joints) {
                        visit(palette[joint.joint], joint.bounds);
                    }
                } else {
                    visit(world[i], primitive.rest);
                }
            }
        }
    }

    ModelBounds TransformBounds(const Mat4& matrix, const ModelBounds& bounds) {
        const Vec3 center = matrix.TransformPoint((bounds.min + bounds.max) * 0.5f);
        const Vec3 half = (bounds.max - bounds.min) * 0.5f;
        // Along each axis the box reaches as far as its three half axes do together
        const auto reach = [&matrix, &half](size_t row) { return std::abs(matrix(row, 0)) * half.x + std::abs(matrix(row, 1)) * half.y + std::abs(matrix(row, 2)) * half.z; };
        const Vec3 around{reach(0), reach(1), reach(2)};
        return {center - around, center + around};
    }

    Optional<ModelBounds> ComputePosedBounds(const ModelData& model, const ModelMeshBounds& bounds, Span<const Mat4> world, Span<const Vector<Mat4>> palettes) {
        Optional<ModelBounds> result;
        VisitPosedBounds(model, bounds, world, palettes, [&result](const Mat4& matrix, const ModelBounds& box) {
            const ModelBounds moved = TransformBounds(matrix, box);
            if (!result) {
                result = moved;
                return;
            }
            Extend(*result, moved.min);
            Extend(*result, moved.max);
        });
        return result;
    }

}  // namespace BECore
