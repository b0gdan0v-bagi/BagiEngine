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

    }  // namespace

    Optional<uint32_t> FindClip(const ModelData& model, PoolString name) {
        for (size_t i = 0; i < model.clips.size(); ++i) {
            if (model.clips[i].name == name) {
                return static_cast<uint32_t>(i);
            }
        }
        return std::nullopt;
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
        played.current = {.clip = playback.clip, .time = 0.0f, .speed = speed, .loop = playback.loop};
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

    void ModelAnimator::Advance(float seconds) {
        if (!(PositiveOrZero(seconds) > 0.0f)) {
            return;
        }
        for (Layer& layer : _layers) {
            AdvanceTrack(layer.current, seconds);
            if (!(layer.fadeDuration > 0.0f)) {
                continue;
            }
            if (!layer.isFromFrozen) {
                AdvanceTrack(layer.outgoing, seconds);
            }
            layer.fadeElapsed += seconds;
            if (layer.fadeElapsed >= layer.fadeDuration) {
                layer.fadeDuration = 0.0f;
            }
        }
    }

    void ModelAnimator::AdvanceTrack(Track& track, float seconds) const {
        if (!track.clip) {
            return;
        }
        // In doubles: a long step at a high speed is past what a float holds
        const double next = static_cast<double>(track.time) + static_cast<double>(seconds) * track.speed;
        track.time = ClipTime(next, _model->clips[*track.clip].duration, track.loop);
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
    }

}  // namespace BECore
