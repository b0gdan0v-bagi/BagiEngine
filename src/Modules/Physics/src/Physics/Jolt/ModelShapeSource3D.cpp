#include "ModelShapeSource3D.h"

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Math/Mat44.h>
#include <Jolt/Math/Quat.h>
#include <Jolt/Math/Vec3.h>
// clang-format on
#include <cmath>

namespace BECore {

    namespace {

        /// The rest transform of a node in Jolt's math: its matrix element by element, else scale first, then rotation, then translation
        JPH::Mat44 LocalMatrix(const ModelNode& node) {
            if (node.matrix) {
                const Mat4& matrix = *node.matrix;
                return {JPH::Vec4(matrix(0, 0), matrix(1, 0), matrix(2, 0), matrix(3, 0)), JPH::Vec4(matrix(0, 1), matrix(1, 1), matrix(2, 1), matrix(3, 1)),
                        JPH::Vec4(matrix(0, 2), matrix(1, 2), matrix(2, 2), matrix(3, 2)), JPH::Vec4(matrix(0, 3), matrix(1, 3), matrix(2, 3), matrix(3, 3))};
            }
            const Quat& turn = node.rest.rotation;
            JPH::Quat rotation(turn.x, turn.y, turn.z, turn.w);
            // A turn that gives no direction (zero, not a number) is the identity, as ModelTransform's is
            const float lengthSq = rotation.LengthSq();
            rotation = (lengthSq > 0.0f && std::isfinite(lengthSq)) ? rotation.Normalized() : JPH::Quat::sIdentity();
            const Vec3& scale = node.rest.scale;
            const Vec3& translation = node.rest.translation;
            return JPH::Mat44::sRotationTranslation(rotation, JPH::Vec3(translation.x, translation.y, translation.z)) * JPH::Mat44::sScale(JPH::Vec3(scale.x, scale.y, scale.z));
        }

        /// The map of every node into the space of the model; a parent comes before its children
        Vector<JPH::Mat44> ComposeNodes(const ModelData& model) {
            Vector<JPH::Mat44> world;
            world.reserve(model.nodes.size());
            for (const ModelNode& node : model.nodes) {
                const JPH::Mat44 local = LocalMatrix(node);
                world.push_back(node.parent ? world[*node.parent] * local : local);
            }
            return world;
        }

        bool Mirrors(const JPH::Mat44& matrix) {
            return matrix.GetDeterminant3x3() < 0.0f;
        }

        template <typename TFunction>
        void ForEachPlacedPrimitive(const ModelData& model, TFunction&& visit) {
            const Vector<JPH::Mat44> world = ComposeNodes(model);
            for (size_t index = 0; index < model.nodes.size(); ++index) {
                const ModelNode& node = model.nodes[index];
                if (!node.mesh || node.isLowerLevel) {
                    continue;
                }
                const bool skinned = node.skin.has_value();
                for (const ModelPrimitive& primitive : model.meshes[*node.mesh].primitives) {
                    visit(primitive, world[index], skinned);
                }
            }
        }

        JPH::Float3 Place(const JPH::Mat44& matrix, bool skinned, const Vec3& position) {
            JPH::Vec3 point(position.x, position.y, position.z);
            if (!skinned) {
                point = matrix * point;
            }
            JPH::Float3 stored;
            point.StoreFloat3(&stored);
            return stored;
        }

    }  // namespace

    Vector<ModelPart3D> CollectModelParts3D(const ModelData& model) {
        Vector<ModelPart3D> parts;
        const Vector<JPH::Mat44> world = ComposeNodes(model);
        for (size_t index = 0; index < model.nodes.size(); ++index) {
            const ModelNode& node = model.nodes[index];
            if (!node.collision) {
                continue;
            }
            ModelPart3D& part = parts.emplace_back();
            part.node = node.name;
            for (const ModelPrimitive& primitive : model.meshes[*node.collision].primitives) {
                for (const Vertex3D& vertex : primitive.mesh.vertices) {
                    part.points.push_back(Place(world[index], false, vertex.position));
                }
            }
        }
        return parts;
    }

    void AppendModelPoints3D(const ModelData& model, Vector<JPH::Float3>& points) {
        ForEachPlacedPrimitive(model, [&](const ModelPrimitive& primitive, const JPH::Mat44& matrix, bool skinned) {
            for (const Vertex3D& vertex : primitive.mesh.vertices) {
                points.push_back(Place(matrix, skinned, vertex.position));
            }
        });
    }

    void AppendModelTriangles3D(const ModelData& model, ModelTriangles3D& triangles) {
        ForEachPlacedPrimitive(model, [&](const ModelPrimitive& primitive, const JPH::Mat44& matrix, bool skinned) {
            const uint32_t first = static_cast<uint32_t>(triangles.vertices.size());
            for (const Vertex3D& vertex : primitive.mesh.vertices) {
                triangles.vertices.push_back(Place(matrix, skinned, vertex.position));
            }
            const bool turned = !skinned && Mirrors(matrix);
            const Vector<uint32_t>& indices = primitive.mesh.indices;
            for (size_t corner = 0; corner + 2 < indices.size(); corner += 3) {
                triangles.indices.push_back(first + indices[corner]);
                triangles.indices.push_back(first + indices[turned ? corner + 2 : corner + 1]);
                triangles.indices.push_back(first + indices[turned ? corner + 1 : corner + 2]);
            }
        });
    }

}  // namespace BECore
