#include "ModelPickBounds.h"

#include <BECore/Model/ModelPose.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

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

    Optional<ModelBounds> ComputeAnimatedSkinBounds(const ModelData& model, const ModelMeshBounds& bounds) {
        ModelPose pose;
        Vector<Mat4> world;
        Vector<Vector<Mat4>> palettes(model.skins.size());
        Optional<ModelBounds> result;
        // Levels of detail count too: a lower level is drawn with its own skin at the place of level 0
        const auto addPose = [&]() {
            ComputeWorldMatrices(model, pose, world);
            for (size_t skin = 0; skin < model.skins.size(); ++skin) {
                ComputeSkinPalette(model.skins[skin], {world.data(), world.size()}, palettes[skin]);
            }
            for (const ModelNode& node : model.nodes) {
                if (!node.mesh || !node.skin) {
                    continue;
                }
                const Vector<ModelPrimitive>& primitives = model.meshes[*node.mesh].primitives;
                const Vector<Mat4>& palette = palettes[*node.skin];
                for (size_t p = 0; p < primitives.size(); ++p) {
                    if (primitives[p].influences.empty() || primitives[p].mesh.indices.empty()) {
                        continue;
                    }
                    for (const JointBounds& joint : bounds[*node.mesh][p].joints) {
                        // As Mesh::GetBounds(): a pose without the joint gives no box, and the renderer draws no such mesh
                        if (joint.joint >= palette.size()) {
                            continue;
                        }
                        const ModelBounds moved = TransformBounds(palette[joint.joint], joint.bounds);
                        if (result) {
                            result->Extend(moved);
                        } else {
                            result = moved;
                        }
                    }
                }
            }
        };

        ResetToRest(model, pose);
        addPose();
        if (!result) {
            return result;
        }
        Vector<float> times;
        for (const ModelClip& clip : model.clips) {
            times.clear();
            for (const ModelChannel& channel : clip.channels) {
                times.insert(times.end(), channel.times.begin(), channel.times.end());
            }
            eastl::sort(times.begin(), times.end());
            times.erase(eastl::unique(times.begin(), times.end()), times.end());
            for (size_t i = 0; i < times.size(); ++i) {
                ResetToRest(model, pose);
                SampleClip(clip, times[i], pose);
                addPose();
                if (i + 1 < times.size()) {
                    ResetToRest(model, pose);
                    SampleClip(clip, (times[i] + times[i + 1]) * 0.5f, pose);
                    addPose();
                }
            }
        }
        const Vec3 size = result->max - result->min;
        const float grow = eastl::max({size.x, size.y, size.z}) * kAnimatedSkinBoundsMargin;
        const Vec3 margin{grow, grow, grow};
        return ModelBounds{result->min - margin, result->max + margin};
    }

}  // namespace BECore
