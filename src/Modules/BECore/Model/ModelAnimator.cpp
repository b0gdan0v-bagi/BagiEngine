#include "ModelAnimator.h"

namespace BECore {

    namespace {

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
        played.playing.Play(playback, [&] { Freeze(played); });
    }

    void ModelAnimator::Stop(uint32_t layer, float fade) {
        ASSERT(layer < _layers.size(), "no such layer");
        Layer& stopped = _layers[layer];
        stopped.playing.Stop(fade, [&] { Freeze(stopped); });
    }

    void ModelAnimator::SetTime(uint32_t layer, float time) {
        ASSERT(layer < _layers.size(), "no such layer");
        ClipHead& head = _layers[layer].playing.current;
        head.Seek(time, DurationOf(head));
    }

    Optional<uint32_t> ModelAnimator::GetClip(uint32_t layer) const {
        ASSERT(layer < _layers.size(), "no such layer");
        return _layers[layer].playing.current.clip;
    }

    float ModelAnimator::GetTime(uint32_t layer) const {
        ASSERT(layer < _layers.size(), "no such layer");
        return _layers[layer].playing.current.time;
    }

    bool ModelAnimator::IsFinished(uint32_t layer) const {
        ASSERT(layer < _layers.size(), "no such layer");
        const ClipHead& head = _layers[layer].playing.current;
        return head.IsFinished(DurationOf(head));
    }

    bool ModelAnimator::IsFading(uint32_t layer) const {
        ASSERT(layer < _layers.size(), "no such layer");
        return _layers[layer].playing.IsFading();
    }

    bool ModelAnimator::IsFading() const {
        return eastl::any_of(_layers.begin(), _layers.end(), [](const Layer& layer) { return layer.playing.IsFading(); });
    }

    bool ModelAnimator::IsMoving() const {
        return eastl::any_of(_layers.begin(), _layers.end(), [this](const Layer& layer) { return layer.weight > 0.0f && layer.playing.IsMoving(DurationOf(layer.playing.current)); });
    }

    float ModelAnimator::DurationOf(const ClipHead& head) const {
        return head.clip ? _model->clips[*head.clip].duration : 0.0f;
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
            ClipFadeTrack& playing = layer.playing;
            const ClipStep step = playing.current.Advance(seconds, DurationOf(playing.current));
            if (passed && playing.current.clip && layer.weight > 0.0f) {
                AppendPassed(index, *playing.current.clip, step, *passed);
            }
            const bool isBaseWithRoot = index == 0 && _rootNode;
            if (!playing.IsFading()) {
                if (isBaseWithRoot) {
                    motion = RootMotion(playing.current, step) * layer.weight;
                }
                continue;
            }
            const float share = MeanFadeShare(playing.fadeElapsed, playing.fadeDuration, seconds);
            const ClipStep outgoingStep = playing.AdvanceOutgoing(seconds, DurationOf(playing.outgoing));
            if (isBaseWithRoot) {
                // What is kept still walks nowhere
                const Vec3 outgoing = playing.isFromFrozen ? Vec3{} : RootMotion(playing.outgoing, outgoingStep);
                motion = (RootMotion(playing.current, step) * share + outgoing * (1.0f - share)) * layer.weight;
            }
            playing.AdvanceFade(seconds);
        }
        return motion;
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

    Vec3 ModelAnimator::RootMotion(const ClipHead& head, const ClipStep& step) const {
        if (!head.clip || _model->nodes[*_rootNode].matrix) {
            return {};
        }
        const ModelClip& clip = _model->clips[*head.clip];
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

    void ModelAnimator::Freeze(Layer& layer) {
        ComputeContent(layer);
        layer.frozen = _content;
    }

    void ModelAnimator::SampleContent(const ClipHead& head, Content& content) const {
        ResetToRest(*_model, content.pose);
        content.shares.assign(_model->nodes.size(), ModelBlendWeights{});
        if (!head.clip) {
            return;
        }
        const ModelClip& clip = _model->clips[*head.clip];
        SampleClip(clip, head.time, content.pose);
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
        const ClipFadeTrack& playing = layer.playing;
        SampleContent(playing.current, _content);
        if (!playing.IsFading()) {
            return;
        }
        if (!playing.isFromFrozen) {
            SampleContent(playing.outgoing, _outgoing);
        }
        const Content& from = playing.isFromFrozen ? layer.frozen : _outgoing;
        const float progress = playing.FadeProgress();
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
            const ClipHead& head = layer.playing.current;
            if (layer.playing.IsFading()) {
                ComputeContent(layer);
                for (size_t i = 0; i < pose.locals.size(); ++i) {
                    if (layer.mask.empty() || layer.mask[i]) {
                        const ModelBlendWeights& share = _content.shares[i];
                        BlendTransform(pose.locals[i], _content.pose.locals[i], {share.translation * layer.weight, share.rotation * layer.weight, share.scale * layer.weight});
                    }
                }
            } else if (head.clip) {
                const ModelClip& clip = _model->clips[*head.clip];
                if (layer.weight >= 1.0f && layer.mask.empty()) {
                    SampleClip(clip, head.time, pose);
                } else {
                    _layerPose = pose;
                    SampleClip(clip, head.time, _layerPose);
                    BlendPose(pose, _layerPose, layer.weight, {layer.mask.data(), layer.mask.size()});
                }
            }
        }
        if (_rootNode) {
            HoldRoot(pose);
        }
    }

}  // namespace BECore
