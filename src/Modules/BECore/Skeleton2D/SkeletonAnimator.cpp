#include "SkeletonAnimator.h"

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

        /**
         * @brief The share of a channel after a fade has run to @p progress, which is written into @p share (it held the share of the side the fade comes from).
         *
         * A side that has no value for the channel gives it no value, only less of a share: the channel then shows what is below by the rest.
         * @return how much of the value of the mix comes from the incoming side (0 when there is none)
         */
        float MixShare(float& share, float incoming, float progress) {
            const float taken = incoming * progress;
            share = share * (1.0f - progress) + taken;
            return share > 0.0f ? taken / share : 0.0f;
        }

        Span<const bool> MaskSpan(const Vector<bool>& mask) {
            return {mask.data(), mask.size()};
        }

    }  // namespace

    SkeletonAnimator::SkeletonAnimator(SkeletonPose& pose) : _pose(&pose), _content(pose.Data()), _from(pose.Data()), _shareOfTo(pose.Data()) {
        for (const SkeletonClip& clip : pose.Data().clips) {
            _maxClipEvents = eastl::max(_maxClipEvents, static_cast<uint32_t>(clip.events.size()));
        }
        AddTrack();
    }

    uint32_t SkeletonAnimator::AddTrack() {
        _tracks.emplace_back(_pose->Data());
        // Each event of the current clip of a track passes at most once per step
        _passed.reserve(_tracks.size() * _maxClipEvents);
        _indices.reserve(_maxClipEvents);
        return GetTrackCount() - 1;
    }

    void SkeletonAnimator::SetTrackWeight(uint32_t track, float weight) {
        ASSERT(track < _tracks.size(), "no such track");
        _tracks[track].weight = eastl::min(PositiveOrZero(weight), 1.0f);
    }

    void SkeletonAnimator::SetTrackMask(uint32_t track, Span<const PoolString> bones) {
        ASSERT(track < _tracks.size(), "no such track");
        ASSERT(track > 0 || bones.empty(), "the base track takes no mask");
        Vector<bool>& mask = _tracks[track].mask;
        if (bones.empty()) {
            mask.clear();
            return;
        }
        const Vector<SkeletonBone>& all = _pose->Data().bones;
        mask.assign(all.size(), false);
        // A parent comes before its children (`SkeletonData::bones`), so its entry is final when they ask
        for (size_t i = 0; i < all.size(); ++i) {
            const bool isNamed = !all[i].name.Empty() && eastl::find(bones.begin(), bones.end(), all[i].name) != bones.end();
            mask[i] = isNamed || (all[i].parent >= 0 && mask[static_cast<size_t>(all[i].parent)]);
        }
    }

    void SkeletonAnimator::Play(uint32_t track, const SkeletonPlayback& playback) {
        ASSERT(track < _tracks.size(), "no such track");
        ASSERT(playback.clip < _pose->Data().clips.size(), "no such clip");
        Track& played = _tracks[track];
        const float speed = PositiveOrZero(playback.speed);
        if (played.current.clip == playback.clip && !playback.restart) {
            played.current.loop = playback.loop;
            played.current.speed = speed;
            return;
        }
        BeginFade(played, playback.fade);
        played.current = {.clip = playback.clip, .time = 0.0f, .speed = speed, .loop = playback.loop, .isAtStart = true};
    }

    void SkeletonAnimator::Stop(uint32_t track, float fade) {
        ASSERT(track < _tracks.size(), "no such track");
        Track& stopped = _tracks[track];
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

    void SkeletonAnimator::SetTime(uint32_t track, float time) {
        ASSERT(track < _tracks.size(), "no such track");
        Playing& playing = _tracks[track].current;
        if (playing.clip && std::isfinite(time)) {
            playing.time = ClipTime(time, _pose->Data().clips[*playing.clip].duration, playing.loop);
            playing.isAtStart = false;
        }
    }

    Optional<uint32_t> SkeletonAnimator::GetClip(uint32_t track) const {
        ASSERT(track < _tracks.size(), "no such track");
        return _tracks[track].current.clip;
    }

    float SkeletonAnimator::GetTime(uint32_t track) const {
        ASSERT(track < _tracks.size(), "no such track");
        return _tracks[track].current.time;
    }

    bool SkeletonAnimator::IsFinished(uint32_t track) const {
        ASSERT(track < _tracks.size(), "no such track");
        const Playing& playing = _tracks[track].current;
        return playing.clip && !playing.loop && playing.time >= _pose->Data().clips[*playing.clip].duration;
    }

    bool SkeletonAnimator::IsFading() const {
        return eastl::any_of(_tracks.begin(), _tracks.end(), [](const Track& track) { return track.fadeDuration > 0.0f; });
    }

    bool SkeletonAnimator::IsMoving() const {
        for (const Track& track : _tracks) {
            if (!(track.weight > 0.0f)) {
                continue;
            }
            if (track.fadeDuration > 0.0f) {
                return true;
            }
            const Playing& playing = track.current;
            if (!playing.clip || !(playing.speed > 0.0f)) {
                continue;
            }
            const float duration = _pose->Data().clips[*playing.clip].duration;
            if (duration > 0.0f && (playing.loop || playing.time < duration)) {
                return true;
            }
        }
        return false;
    }

    Span<const SkeletonPassedEvent> SkeletonAnimator::Advance(float seconds) {
        _passed.clear();
        if (!(PositiveOrZero(seconds) > 0.0f)) {
            return {};
        }
        for (uint32_t index = 0; index < GetTrackCount(); ++index) {
            Track& track = _tracks[index];
            const ClipStep step = AdvanceClip(track.current, seconds);
            if (track.current.clip && track.weight > 0.0f) {
                AppendPassed(index, *track.current.clip, step);
            }
            if (!(track.fadeDuration > 0.0f)) {
                continue;
            }
            // What is kept still plays nowhere
            if (!track.isFromFrozen) {
                AdvanceClip(track.outgoing, seconds);
            }
            track.fadeElapsed += seconds;
            if (track.fadeElapsed >= track.fadeDuration) {
                track.fadeDuration = 0.0f;
            }
        }
        return {_passed.data(), _passed.size()};
    }

    SkeletonAnimator::ClipStep SkeletonAnimator::AdvanceClip(Playing& playing, float seconds) const {
        ClipStep step;
        if (!playing.clip) {
            return step;
        }
        const float duration = _pose->Data().clips[*playing.clip].duration;
        step.from = playing.time;
        step.includesFrom = playing.isAtStart;
        // In doubles: a long step at a high speed is past what a float holds
        step.length = static_cast<double>(seconds) * playing.speed;
        const double next = static_cast<double>(playing.time) + step.length;
        playing.time = ClipTime(next, duration, playing.loop);
        playing.isAtStart = false;
        step.to = playing.time;
        if (playing.loop && duration > 0.0f) {
            step.wraps = std::round((next - step.to) / duration);
        }
        return step;
    }

    void SkeletonAnimator::AppendPassed(uint32_t track, uint32_t clip, const ClipStep& step) {
        const SkeletonClip& played = _pose->Data().clips[clip];
        _indices.clear();
        if (step.wraps > 0.0) {
            // An event at the very end is the end of this loop; the next one starts after it
            CollectClipEvents(played, step.from, played.duration, step.includesFrom, _indices);
            if (step.length < played.duration) {
                CollectClipEvents(played, 0.0f, step.to, true, _indices);
            } else if (!step.includesFrom) {
                // A step as long as the clip passed everything once: what lies between the start and where it began is its second part
                CollectClipEvents(played, 0.0f, step.from, true, _indices);
            }
        } else {
            CollectClipEvents(played, step.from, step.to, step.includesFrom, _indices);
        }
        for (const uint32_t eventIndex : _indices) {
            _passed.push_back({.track = track, .clip = clip, .eventIndex = eventIndex, .name = played.events[eventIndex].name});
        }
    }

    void SkeletonAnimator::BeginFade(Track& track, float fade) {
        const float duration = PositiveOrZero(fade);
        if (duration > 0.0f) {
            // Over a fade that runs, the track as it is now is kept still: whichever way it goes on from here, nothing jumps
            const bool interrupts = track.fadeDuration > 0.0f;
            if (interrupts) {
                ComputeContent(track);  // reads what the running fade comes from, so the track changes only after it
                track.frozen = _content;
            } else {
                track.outgoing = track.current;
            }
            track.isFromFrozen = interrupts;
        }
        track.fadeDuration = duration;
        track.fadeElapsed = 0.0f;
    }

    void SkeletonAnimator::SampleContent(const Playing& playing, const Track& track, Content& content) const {
        content.pose.ResetToSetup();
        content.shares.Clear();
        if (playing.clip) {
            const SkeletonData& data = _pose->Data();
            SampleClip(data, data.clips[*playing.clip], playing.time, content.pose, 1.0f, {.boneMask = MaskSpan(track.mask), .shares = &content.shares});
        }
    }

    void SkeletonAnimator::ComputeContent(const Track& track) {
        SampleContent(track.current, track, _content);
        if (!(track.fadeDuration > 0.0f)) {
            return;
        }
        if (track.isFromFrozen) {
            _from = track.frozen;
        } else {
            SampleContent(track.outgoing, track, _from);
        }
        const float progress = track.fadeElapsed / track.fadeDuration;
        for (size_t i = 0; i < _from.shares.bones.size(); ++i) {
            SkeletonChannelShares::Bone& share = _from.shares.bones[i];
            const SkeletonChannelShares::Bone& incoming = _content.shares.bones[i];
            _shareOfTo.bones[i] = {MixShare(share.rotate, incoming.rotate, progress), MixShare(share.translate, incoming.translate, progress), MixShare(share.scale, incoming.scale, progress),
                                   MixShare(share.shear, incoming.shear, progress)};
        }
        for (size_t i = 0; i < _from.shares.slots.size(); ++i) {
            SkeletonChannelShares::Slot& share = _from.shares.slots[i];
            const SkeletonChannelShares::Slot& incoming = _content.shares.slots[i];
            _shareOfTo.slots[i] = {MixShare(share.color, incoming.color, progress), MixShare(share.attachment, incoming.attachment, progress)};
        }
        _shareOfTo.drawOrder = MixShare(_from.shares.drawOrder, _content.shares.drawOrder, progress);
        // The mix is made on the side the fade comes from, which then is the content of the track
        BlendPoseInto(_from.pose, _content.pose, _shareOfTo, 1.0f);
        eastl::swap(_content, _from);
    }

    void SkeletonAnimator::Evaluate() {
        _pose->ResetToSetup();
        const SkeletonData& data = _pose->Data();
        for (const Track& track : _tracks) {
            if (!(track.weight > 0.0f)) {
                continue;
            }
            if (track.fadeDuration > 0.0f) {
                ComputeContent(track);
                BlendPoseInto(*_pose, _content.pose, _content.shares, track.weight);
            } else if (track.current.clip) {
                SampleClip(data, data.clips[*track.current.clip], track.current.time, *_pose, track.weight, {.boneMask = MaskSpan(track.mask)});
            }
        }
        _pose->ComputeWorld();
    }

}  // namespace BECore
