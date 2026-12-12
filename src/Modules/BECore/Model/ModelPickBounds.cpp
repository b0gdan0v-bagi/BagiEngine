#include "ModelPickBounds.h"

namespace BECore {

    namespace {

        ModelPrimitiveBounds ComputePrimitiveBounds(const ModelPrimitive& primitive) {
            ModelPrimitiveBounds result;
            const Vector<Vertex3D>& vertices = primitive.mesh.vertices;
            if (vertices.empty()) {
                return result;
            }
            result.rest = {vertices.front().position, vertices.front().position};
            JointBoundsBuilder joints(result.joints);
            for (size_t i = 0; i < vertices.size(); ++i) {
                const Vec3& position = vertices[i].position;
                result.rest.Extend(position);
                if (primitive.influences.empty()) {
                    continue;
                }
                const ModelSkinInfluence& influence = primitive.influences[i];
                for (size_t k = 0; k < kInfluencesPerVertex; ++k) {
                    if (influence.weights[k] > 0.0f) {
                        joints.Add(influence.joints[k], position);
                    }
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
            if (!node.mesh || node.isLowerLevel) {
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
                    for (const JointBounds& joint : primitive.joints) {
                        visit(palette[joint.joint], joint.bounds);
                    }
                } else {
                    visit(world[i], primitive.rest);
                }
            }
        }
    }

    Optional<ModelBounds> ComputePosedBounds(const ModelData& model, const ModelMeshBounds& bounds, Span<const Mat4> world, Span<const Vector<Mat4>> palettes) {
        Optional<ModelBounds> result;
        VisitPosedBounds(model, bounds, world, palettes, [&result](const Mat4& matrix, const ModelBounds& box) {
            const ModelBounds moved = TransformBounds(matrix, box);
            if (!result) {
                result = moved;
                return;
            }
            result->Extend(moved);
        });
        return result;
    }

}  // namespace BECore
