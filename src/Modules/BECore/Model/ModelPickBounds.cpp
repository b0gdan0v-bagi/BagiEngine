#include "ModelPickBounds.h"

#include <BECore/Model/ModelAnimator.h>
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

        /// What one moment of ComputeAnimatedSkinBounds() costs without the channels of its clip, in units of kMaxAnimatedSkinBoundsWork
        uint64_t ComputePoseWork(const ModelData& model, const ModelMeshBounds& bounds) {
            // Per mesh first: any number of nodes may share one with any number of primitives
            Vector<uint64_t> meshes(bounds.size(), 0);
            for (size_t mesh = 0; mesh < bounds.size(); ++mesh) {
                for (const ModelPrimitiveBounds& primitive : bounds[mesh]) {
                    meshes[mesh] += 1 + primitive.joints.size();
                }
            }
            uint64_t work = model.nodes.size();
            for (const ModelSkin& skin : model.skins) {
                work += skin.joints.size();
            }
            for (const ModelNode& node : model.nodes) {
                if (node.mesh && node.skin) {
                    work += meshes[*node.mesh];
                }
            }
            return work;
        }

        /// The times of the keys of @p clip, each once; where they and the points halfway pass kMaxAnimatedSkinBoundsMoments, half that many
        /// evenly apart instead
        Vector<float> CollectSampleTimes(const ModelClip& clip, Vector<float>& scratch) {
            scratch.clear();
            for (const ModelChannel& channel : clip.channels) {
                scratch.insert(scratch.end(), channel.times.begin(), channel.times.end());
            }
            eastl::sort(scratch.begin(), scratch.end());
            scratch.erase(eastl::unique(scratch.begin(), scratch.end()), scratch.end());
            // Each time gives two moments, but the last one
            if (scratch.size() * 2 <= kMaxAnimatedSkinBoundsMoments + 1) {
                return Vector<float>(scratch.begin(), scratch.end());
            }
            const float first = scratch.front();
            const float span = scratch.back() - first;
            Vector<float> times(kMaxAnimatedSkinBoundsMoments / 2);
            for (size_t i = 0; i < times.size(); ++i) {
                times[i] = first + span * static_cast<float>(i) / static_cast<float>(times.size() - 1);
            }
            return times;
        }

        /// The keys of @p times and the points halfway between two
        uint64_t CountMoments(const Vector<float>& times) {
            return times.empty() ? 0 : times.size() * 2 - 1;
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
        Optional<ModelBounds> posed;
        const Optional<uint32_t> root = FindRootJoint(model);
        Vec3 restRoot;
        // Levels of detail count too: a lower level is drawn with its own skin at the place of level 0
        const auto addPose = [&]() {
            posed.reset();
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
                        if (posed) {
                            posed->Extend(moved);
                        } else {
                            posed = moved;
                        }
                    }
                }
            }
            if (!posed) {
                return;
            }
            if (result) {
                result->Extend(*posed);
            } else {
                result = posed;
            }
            // Root motion moves the root and all below it back to the root's X and Z at rest; the joints of a skin hang from its root
            if (root && !model.nodes[*root].matrix) {
                const Vec3 at = world[*root].TransformPoint({});
                const Vec3 back{restRoot.x - at.x, 0.0f, restRoot.z - at.z};
                result->Extend(ModelBounds{posed->min + back, posed->max + back});
            }
        };

        ResetToRest(model, pose);
        ComputeWorldMatrices(model, pose, world);
        if (root) {
            restRoot = world[*root].TransformPoint({});
        }
        addPose();
        if (!result) {
            return result;
        }
        const auto addMoment = [&](const ModelClip& clip, float time) {
            ResetToRest(model, pose);
            SampleClip(clip, time, pose);
            addPose();
        };

        const uint64_t poseWork = ComputePoseWork(model, bounds);
        Vector<float> scratch;
        Vector<Vector<float>> clipTimes;
        clipTimes.reserve(model.clips.size());
        uint64_t wanted = 0;
        for (const ModelClip& clip : model.clips) {
            clipTimes.push_back(CollectSampleTimes(clip, scratch));
            wanted += CountMoments(clipTimes.back()) * (poseWork + clip.channels.size());
        }
        // The rest pose is spent already
        uint64_t left = kMaxAnimatedSkinBoundsWork - eastl::min(poseWork, kMaxAnimatedSkinBoundsWork);
        const bool fits = wanted <= left;
        for (size_t c = 0; c < model.clips.size(); ++c) {
            const ModelClip& clip = model.clips[c];
            const Vector<float>& times = clipTimes[c];
            const uint64_t cost = poseWork + clip.channels.size();
            const uint64_t full = CountMoments(times);
            // What a clip leaves of its share goes to the ones after it; two moments are its first and last key
            const uint64_t moments = fits ? full : eastl::min(full, eastl::max<uint64_t>(left / (model.clips.size() - c) / cost, 2));
            if (moments * cost > left) {
                break;
            }
            left -= moments * cost;
            if (moments < full) {
                const float first = times.front();
                const float span = times.back() - first;
                for (uint64_t i = 0; i < moments; ++i) {
                    addMoment(clip, first + span * static_cast<float>(i) / static_cast<float>(moments - 1));
                }
                continue;
            }
            for (size_t i = 0; i < times.size(); ++i) {
                addMoment(clip, times[i]);
                if (i + 1 < times.size()) {
                    addMoment(clip, (times[i] + times[i + 1]) * 0.5f);
                }
            }
        }
        const Vec3 size = result->max - result->min;
        const float grow = eastl::max({size.x, size.y, size.z}) * kAnimatedSkinBoundsMargin;
        const Vec3 margin{grow, grow, grow};
        return ModelBounds{result->min - margin, result->max + margin};
    }

}  // namespace BECore
