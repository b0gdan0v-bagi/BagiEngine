#include "ModelPose.h"

namespace BECore {

    namespace {

        Quat ToQuat(const Vec4& value) {
            return {value.x, value.y, value.z, value.w};
        }

        Vec4 SampleChannel(const ModelChannel& channel, float time) {
            const Vector<float>& times = channel.times;
            const bool cubic = channel.interpolation == ModelInterpolation::CubicSpline;
            const size_t perKey = cubic ? kValuesPerCubicKey : 1;
            const size_t value = cubic ? 1 : 0;  // between the tangents
            // Written so that a time that is not a number holds the first key
            if (!(time > times.front())) {
                return channel.values[value];
            }
            if (time >= times.back()) {
                return channel.values[(times.size() - 1) * perKey + value];
            }
            const size_t next = static_cast<size_t>(std::upper_bound(times.begin(), times.end(), time) - times.begin());
            const size_t key = next - 1;
            const Vec4& from = channel.values[key * perKey + value];
            if (channel.interpolation == ModelInterpolation::Step) {
                return from;
            }
            const Vec4& to = channel.values[next * perKey + value];
            const float interval = times[next] - times[key];
            const float t = (time - times[key]) / interval;
            const bool rotation = channel.path == ModelChannelPath::Rotation;
            if (!cubic) {
                if (!rotation) {
                    return from + (to - from) * t;
                }
                const Quat turned = Slerp(ToQuat(from), ToQuat(to), t);
                return {turned.x, turned.y, turned.z, turned.w};
            }

            // The cubic Hermite spline of glTF: the tangents are per second, so they are scaled by the length of the interval
            const Vec4& outTangent = channel.values[key * perKey + value + 1];
            const Vec4& inTangent = channel.values[next * perKey];
            const float t2 = t * t;
            const float t3 = t2 * t;
            const Vec4 result = from * (2.0f * t3 - 3.0f * t2 + 1.0f) + outTangent * (interval * (t3 - 2.0f * t2 + t)) + to * (-2.0f * t3 + 3.0f * t2) + inTangent * (interval * (t3 - t2));
            if (!rotation) {
                return result;
            }
            const Quat unit = UnitRotation(result);
            return {unit.x, unit.y, unit.z, unit.w};
        }

        void ApplyChannel(const ModelChannel& channel, float time, ModelTransform& local) {
            const Vec4 value = SampleChannel(channel, time);
            switch (channel.path) {
                case ModelChannelPath::Translation:
                    local.translation = value.XYZ();
                    break;
                case ModelChannelPath::Rotation:
                    local.rotation = ToQuat(value);
                    break;
                case ModelChannelPath::Scale:
                    local.scale = value.XYZ();
                    break;
            }
        }

    }  // namespace

    void ResetToRest(const ModelData& model, ModelPose& pose) {
        pose.locals.resize(model.nodes.size());
        for (size_t i = 0; i < model.nodes.size(); ++i) {
            pose.locals[i] = model.nodes[i].rest;
        }
    }

    void BlendTransform(ModelTransform& transform, const ModelTransform& target, const ModelBlendWeights& weights) {
        const auto mix = [](Vec3& value, const Vec3& toward, float weight) {
            if (weight >= 1.0f) {
                value = toward;
            } else if (weight > 0.0f) {
                value = value + (toward - value) * weight;
            }
        };
        mix(transform.translation, target.translation, weights.translation);
        mix(transform.scale, target.scale, weights.scale);
        if (weights.rotation >= 1.0f) {
            transform.rotation = target.rotation;
        } else if (weights.rotation > 0.0f) {
            transform.rotation = Slerp(transform.rotation, target.rotation, weights.rotation);
        }
    }

    void BlendPose(ModelPose& pose, const ModelPose& target, float weight, Span<const bool> mask) {
        ASSERT(pose.locals.size() == target.locals.size(), "the poses are of different models");
        ASSERT(mask.empty() || mask.size() == pose.locals.size(), "the mask is not of the model of the pose");
        for (size_t i = 0; i < pose.locals.size(); ++i) {
            if (mask.empty() || mask[i]) {
                BlendTransform(pose.locals[i], target.locals[i], {weight, weight, weight});
            }
        }
    }

    Optional<uint32_t> FindNode(const ModelData& model, PoolString name) {
        if (name.Empty()) {
            return std::nullopt;
        }
        for (size_t i = 0; i < model.nodes.size(); ++i) {
            if (model.nodes[i].name == name) {
                return static_cast<uint32_t>(i);
            }
        }
        return std::nullopt;
    }

    void MakeNodeMask(const ModelData& model, Span<const PoolString> roots, Vector<bool>& mask) {
        mask.assign(model.nodes.size(), false);
        // A parent comes before its children (ModelData::nodes), so its entry is final when they ask
        for (size_t i = 0; i < model.nodes.size(); ++i) {
            const ModelNode& node = model.nodes[i];
            const bool named = !node.name.Empty() && eastl::find(roots.begin(), roots.end(), node.name) != roots.end();
            mask[i] = named || (node.parent && mask[*node.parent]);
        }
    }

    void SampleClip(const ModelClip& clip, float time, ModelPose& pose) {
        for (const ModelChannel& channel : clip.channels) {
            ASSERT(channel.node < pose.locals.size(), "the pose is not of the model of the clip");
            ApplyChannel(channel, time, pose.locals[channel.node]);
        }
    }

    ModelTransform SampleNode(const ModelData& model, const ModelClip& clip, uint32_t node, float time) {
        ASSERT(node < model.nodes.size(), "no such node");
        ModelTransform local = model.nodes[node].rest;
        for (const ModelChannel& channel : clip.channels) {
            if (channel.node == node) {
                ApplyChannel(channel, time, local);
            }
        }
        return local;
    }

    void ComputeWorldMatrices(const ModelData& model, const ModelPose& pose, Vector<Mat4>& world) {
        ASSERT(pose.locals.size() == model.nodes.size(), "the pose is not of this model");
        world.resize(model.nodes.size());
        // A parent comes before its children (ModelData::nodes), so one pass is enough
        for (size_t i = 0; i < model.nodes.size(); ++i) {
            const ModelNode& node = model.nodes[i];
            const Mat4 local = node.matrix ? *node.matrix : pose.locals[i].ToMat4();
            world[i] = node.parent ? world[*node.parent] * local : local;
        }
    }

    void ComputeSkinPalette(const ModelSkin& skin, Span<const Mat4> world, Vector<Mat4>& palette) {
        palette.resize(skin.joints.size());
        for (size_t i = 0; i < skin.joints.size(); ++i) {
            ASSERT(skin.joints[i] < world.size(), "the matrices are not of the model of the skin");
            palette[i] = world[skin.joints[i]] * skin.inverseBindMatrices[i];
        }
    }

}  // namespace BECore
