#include "ModelAnimator.h"

#include <cmath>

namespace BECore {

    namespace {

        float PositiveOrZero(float value) {
            return value > 0.0f && std::isfinite(value) ? value : 0.0f;
        }

        /// Where a clip of @p duration seconds is at @p time: a looping one wraps, a one-shot holds its ends
        float ClipTime(double time, float duration, bool loop) {
            if (!(duration > 0.0f)) {
                return 0.0f;
            }
            if (!loop) {
                return static_cast<float>(eastl::clamp(time, 0.0, static_cast<double>(duration)));
            }
            double wrapped = std::fmod(time, static_cast<double>(duration));
            if (wrapped < 0.0) {
                wrapped += duration;
            }
            // Rounding to float may reach the end, which of a loop is its start
            const float result = static_cast<float>(wrapped);
            return result < duration ? result : 0.0f;
        }

        /// The mean share of the incoming side of a fade over a step of @p seconds, so what it weighs does not depend on the frame rate
        float MeanFadeShare(float elapsed, float duration, float seconds) {
            const float ramp = eastl::min(seconds, duration - elapsed);
            const float rampShare = (elapsed + ramp * 0.5f) / duration;
            return (rampShare * ramp + (seconds - ramp)) / seconds;
        }

    }  // namespace

    Optional<uint32_t> FindClip(const ModelData& model, PoolString name) {
        for (size_t i = 0; i < model.clips.size(); ++i) {
            if (model.clips[i].name == name) {
                return static_cast<uint32_t>(i);
            }
        }
        return std::nullopt;
    }

    Optional<uint32_t> FindRootJoint(const ModelData& model) {
        Optional<uint32_t> top;
        size_t topDepth = 0;
        if (model.skins.empty()) {
            return top;
        }
        for (const uint32_t joint : model.skins.front().joints) {
            size_t depth = 0;
            for (Optional<uint32_t> parent = model.nodes[joint].parent; parent; parent = model.nodes[*parent].parent) {
                ++depth;
            }
            if (!top || depth < topDepth) {
                top = joint;
                topDepth = depth;
            }
        }
        return top;
    }

    ModelAnimator::ModelAnimator(const ModelData& model) : _model(&model) {
        AddLayer();
    }

    uint32_t ModelAnimator::AddLayer() {
        _layers.emplace_back();
        return GetLayerCount() - 1;
    }

    void ModelAnimator::SetLayerWeight(uint32_t layer, float weight) {
        ASSERT(layer < _layers.size(), "no such layer");
        _layers[layer].weight = eastl::min(PositiveOrZero(weight), 1.0f);
    }

    void ModelAnimator::SetLayerMask(uint32_t layer, Span<const PoolString> joints) {
        ASSERT(layer < _layers.size(), "no such layer");
        ASSERT(layer > 0 || joints.empty(), "the base layer takes no mask");
        Vector<bool>& mask = _layers[layer].mask;
        if (joints.empty()) {
            mask.clear();
        } else {
            MakeNodeMask(*_model, joints, mask);
        }
    }

    void ModelAnimator::Play(uint32_t layer, const ModelPlayback& playback) {
        ASSERT(layer < _layers.size(), "no such layer");
        ASSERT(playback.clip < _model->clips.size(), "no such clip");
        Layer& played = _layers[layer];
        const float speed = PositiveOrZero(playback.speed);
        if (played.current.clip == playback.clip && !playback.restart) {
            played.current.loop = playback.loop;
            played.current.speed = speed;
            return;
        }
        BeginFade(played, playback.fade);
        played.current = {.clip = playback.clip, .time = 0.0f, .speed = speed, .loop = playback.loop, .isAtStart = true};
    }

    void ModelAnimator::Stop(uint32_t layer, float fade) {
        ASSERT(layer < _layers.size(), "no such layer");
        Layer& stopped = _layers[layer];
        if (!stopped.current.clip) {
            // A fade out that runs is not started over, or a Stop() every frame would never end it
            if (!(PositiveOrZero(fade) > 0.0f)) {
                stopped.fadeDuration = 0.0f;
            }
            return;
        }
        BeginFade(stopped, fade);
        stopped.current = {};
    }

    void ModelAnimator::SetTime(uint32_t layer, float time) {
        ASSERT(layer < _layers.size(), "no such layer");
        Track& track = _layers[layer].current;
        if (track.clip && std::isfinite(time)) {
            track.time = ClipTime(time, _model->clips[*track.clip].duration, track.loop);
            track.isAtStart = false;
        }
    }

    Optional<uint32_t> ModelAnimator::GetClip(uint32_t layer) const {
        ASSERT(layer < _layers.size(), "no such layer");
        return _layers[layer].current.clip;
    }

    float ModelAnimator::GetTime(uint32_t layer) const {
        ASSERT(layer < _layers.size(), "no such layer");
        return _layers[layer].current.time;
    }

    bool ModelAnimator::IsFinished(uint32_t layer) const {
        ASSERT(layer < _layers.size(), "no such layer");
        const Track& track = _layers[layer].current;
        return track.clip && !track.loop && track.time >= _model->clips[*track.clip].duration;
    }

    bool ModelAnimator::IsFading(uint32_t layer) const {
        ASSERT(layer < _layers.size(), "no such layer");
        return _layers[layer].fadeDuration > 0.0f;
    }

    bool ModelAnimator::IsMoving() const {
        for (const Layer& layer : _layers) {
            if (!(layer.weight > 0.0f)) {
                continue;
            }
            if (layer.fadeDuration > 0.0f) {
                return true;
            }
            const Track& track = layer.current;
            if (!track.clip || !(track.speed > 0.0f)) {
                continue;
            }
            const float duration = _model->clips[*track.clip].duration;
            if (duration > 0.0f && (track.loop || track.time < duration)) {
                return true;
            }
        }
        return false;
    }

    void ModelAnimator::SetEvents(Span<const ModelClipEvent> events) {
        _events.clear();
        for (const ModelClipEvent& event : events) {
            ASSERT(event.clip < _model->clips.size(), "no such clip");
            const ModelClip& clip = _model->clips[event.clip];
            if (!(event.time >= 0.0f && event.time <= clip.duration)) {
                LOG_WARNING("[ModelAnimator] The event '{}' at {} s never fires: clip '{}' is {} s long", event.name.ToStringView(), event.time, clip.name.ToStringView(), clip.duration);
                continue;
            }
            const auto later = eastl::upper_bound(_events.begin(), _events.end(), event.time, [](float time, const ModelClipEvent& other) { return time < other.time; });
            _events.insert(later, event);
        }
    }

    void ModelAnimator::SetRootMotion(Optional<uint32_t> node) {
        ASSERT(!node || *node < _model->nodes.size(), "no such node");
        _rootNode = node;
    }

    Vec3 ModelAnimator::Advance(float seconds, Vector<ModelPassedEvent>* passed) {
        Vec3 motion;
        if (!(PositiveOrZero(seconds) > 0.0f)) {
            return motion;
        }
        for (uint32_t index = 0; index < GetLayerCount(); ++index) {
            Layer& layer = _layers[index];
            const ClipStep step = AdvanceTrack(layer.current, seconds);
            if (passed && layer.current.clip && layer.weight > 0.0f) {
                AppendPassed(index, *layer.current.clip, step, *passed);
            }
            const bool isBaseWithRoot = index == 0 && _rootNode;
            if (!(layer.fadeDuration > 0.0f)) {
                if (isBaseWithRoot) {
                    motion = RootMotion(layer.current, step) * layer.weight;
                }
                continue;
            }
            const float share = MeanFadeShare(layer.fadeElapsed, layer.fadeDuration, seconds);
            // What is kept still walks nowhere
            const ClipStep outgoingStep = layer.isFromFrozen ? ClipStep{} : AdvanceTrack(layer.outgoing, seconds);
            if (isBaseWithRoot) {
                const Vec3 outgoing = layer.isFromFrozen ? Vec3{} : RootMotion(layer.outgoing, outgoingStep);
                motion = (RootMotion(layer.current, step) * share + outgoing * (1.0f - share)) * layer.weight;
            }
            layer.fadeElapsed += seconds;
            if (layer.fadeElapsed >= layer.fadeDuration) {
                layer.fadeDuration = 0.0f;
            }
        }
        return motion;
    }

    ModelAnimator::ClipStep ModelAnimator::AdvanceTrack(Track& track, float seconds) const {
        ClipStep step;
        if (!track.clip) {
            return step;
        }
        const float duration = _model->clips[*track.clip].duration;
        step.from = track.time;
        step.includesFrom = track.isAtStart;
        // In doubles: a long step at a high speed is past what a float holds
        step.length = static_cast<double>(seconds) * track.speed;
        const double next = static_cast<double>(track.time) + step.length;
        track.time = ClipTime(next, duration, track.loop);
        track.isAtStart = false;
        step.to = track.time;
        if (track.loop && duration > 0.0f) {
            step.wraps = std::round((next - step.to) / duration);
        }
        return step;
    }

    void ModelAnimator::AppendPassed(uint32_t layer, uint32_t clip, const ClipStep& step, Vector<ModelPassedEvent>& passed) const {
        const float duration = _model->clips[clip].duration;
        const auto isAhead = [&step](float time) { return time > step.from || (step.includesFrom && time >= step.from); };
        const auto append = [&](bool ahead, float end) {
            for (const ModelClipEvent& event : _events) {
                if (event.clip == clip && isAhead(event.time) == ahead && event.time <= end) {
                    passed.push_back({.layer = layer, .clip = clip, .name = event.name});
                }
            }
        };
        const bool wrapped = step.wraps > 0.0;
        append(true, wrapped ? duration : step.to);
        if (wrapped) {
            // A step as long as the clip passed everything, whatever lies between its end and where it began
            append(false, step.length >= duration ? duration : step.to);
        }
    }

    Vec3 ModelAnimator::RootMotion(const Track& track, const ClipStep& step) const {
        if (!track.clip || _model->nodes[*_rootNode].matrix) {
            return {};
        }
        const ModelClip& clip = _model->clips[*track.clip];
        const auto at = [&](float time) { return SampleNode(*_model, clip, *_rootNode, time).translation; };
        Vec3 walked = at(step.to) - at(step.from);
        if (step.wraps > 0.0) {
            walked = walked + (at(clip.duration) - at(0.0f)) * static_cast<float>(step.wraps);
        }
        for (Optional<uint32_t> parent = _model->nodes[*_rootNode].parent; parent; parent = _model->nodes[*parent].parent) {
            const ModelNode& node = _model->nodes[*parent];
            const Mat4 local = node.matrix ? *node.matrix : SampleNode(*_model, clip, *parent, step.to).ToMat4();
            walked = local.TransformDirection(walked);
        }
        return {walked.x, 0.0f, walked.z};
    }

    void ModelAnimator::HoldRoot(ModelPose& pose) const {
        const ModelNode& root = _model->nodes[*_rootNode];
        if (root.matrix) {
            return;
        }
        Mat4 parents;
        for (Optional<uint32_t> parent = root.parent; parent; parent = _model->nodes[*parent].parent) {
            const ModelNode& node = _model->nodes[*parent];
            parents = (node.matrix ? *node.matrix : pose.locals[*parent].ToMat4()) * parents;
        }
        // Under a parent squashed flat there is no way back from the space of the model: the root stays as the clips have it
        const Optional<Mat4> back = parents.Inverse();
        if (!back) {
            return;
        }
        Vec3& translation = pose.locals[*_rootNode].translation;
        const Vec3 moved = parents.TransformDirection(translation - root.rest.translation);
        translation = root.rest.translation + back->TransformDirection({0.0f, moved.y, 0.0f});
    }

    void ModelAnimator::BeginFade(Layer& layer, float fade) {
        const float duration = PositiveOrZero(fade);
        if (duration > 0.0f) {
            // Over a fade that runs, the layer as it is now is kept still: whichever way it goes on from here, nothing jumps
            const bool interrupts = layer.fadeDuration > 0.0f;
            if (interrupts) {
                ComputeContent(layer);  // reads what the running fade comes from, so the layer changes only after it
                layer.frozen = _content;
            } else {
                layer.outgoing = layer.current;
            }
            layer.isFromFrozen = interrupts;
        }
        layer.fadeDuration = duration;
        layer.fadeElapsed = 0.0f;
    }

    void ModelAnimator::SampleContent(const Track& track, Content& content) const {
        ResetToRest(*_model, content.pose);
        content.shares.assign(_model->nodes.size(), ModelBlendWeights{});
        if (!track.clip) {
            return;
        }
        const ModelClip& clip = _model->clips[*track.clip];
        SampleClip(clip, track.time, content.pose);
        for (const ModelChannel& channel : clip.channels) {
            ModelBlendWeights& share = content.shares[channel.node];
            switch (channel.path) {
                case ModelChannelPath::Translation:
                    share.translation = 1.0f;
                    break;
                case ModelChannelPath::Rotation:
                    share.rotation = 1.0f;
                    break;
                case ModelChannelPath::Scale:
                    share.scale = 1.0f;
                    break;
            }
        }
    }

    void ModelAnimator::ComputeContent(const Layer& layer) {
        SampleContent(layer.current, _content);
        if (!(layer.fadeDuration > 0.0f)) {
            return;
        }
        if (!layer.isFromFrozen) {
            SampleContent(layer.outgoing, _outgoing);
        }
        const Content& from = layer.isFromFrozen ? layer.frozen : _outgoing;
        const float progress = layer.fadeElapsed / layer.fadeDuration;
        for (size_t i = 0; i < _model->nodes.size(); ++i) {
            ModelBlendWeights& share = _content.shares[i];
            // A side that leaves a part to what is below gives it no value, only less of a share
            const auto mixShare = [progress](float fromShare, float& toShare) {
                const float incoming = toShare * progress;
                toShare = fromShare * (1.0f - progress) + incoming;
                return toShare > 0.0f ? incoming / toShare : 0.0f;
            };
            const ModelBlendWeights towards{mixShare(from.shares[i].translation, share.translation), mixShare(from.shares[i].rotation, share.rotation), mixShare(from.shares[i].scale, share.scale)};
            ModelTransform mixed = from.pose.locals[i];
            BlendTransform(mixed, _content.pose.locals[i], towards);
            _content.pose.locals[i] = mixed;
        }
    }

    void ModelAnimator::Evaluate(ModelPose& pose) {
        ResetToRest(*_model, pose);
        for (const Layer& layer : _layers) {
            if (!(layer.weight > 0.0f)) {
                continue;
            }
            if (layer.fadeDuration > 0.0f) {
                ComputeContent(layer);
                for (size_t i = 0; i < pose.locals.size(); ++i) {
                    if (layer.mask.empty() || layer.mask[i]) {
                        const ModelBlendWeights& share = _content.shares[i];
                        BlendTransform(pose.locals[i], _content.pose.locals[i], {share.translation * layer.weight, share.rotation * layer.weight, share.scale * layer.weight});
                    }
                }
            } else if (layer.current.clip) {
                const ModelClip& clip = _model->clips[*layer.current.clip];
                if (layer.weight >= 1.0f && layer.mask.empty()) {
                    SampleClip(clip, layer.current.time, pose);
                } else {
                    _layerPose = pose;
                    SampleClip(clip, layer.current.time, _layerPose);
                    BlendPose(pose, _layerPose, layer.weight, {layer.mask.data(), layer.mask.size()});
                }
            }
        }
        if (_rootNode) {
            HoldRoot(pose);
        }
    }

}  // namespace BECore
