#include "SkeletonAnimator.h"

namespace BECore {

    namespace {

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
        played.playing.Play(playback, [&] { Freeze(played); });
    }

    void SkeletonAnimator::Stop(uint32_t track, float fade) {
        ASSERT(track < _tracks.size(), "no such track");
        Track& stopped = _tracks[track];
        stopped.playing.Stop(fade, [&] { Freeze(stopped); });
    }

    void SkeletonAnimator::SetTime(uint32_t track, float time) {
        ASSERT(track < _tracks.size(), "no such track");
        ClipHead& head = _tracks[track].playing.current;
        head.Seek(time, DurationOf(head));
    }

    Optional<uint32_t> SkeletonAnimator::GetClip(uint32_t track) const {
        ASSERT(track < _tracks.size(), "no such track");
        return _tracks[track].playing.current.clip;
    }

    float SkeletonAnimator::GetTime(uint32_t track) const {
        ASSERT(track < _tracks.size(), "no such track");
        return _tracks[track].playing.current.time;
    }

    bool SkeletonAnimator::IsFinished(uint32_t track) const {
        ASSERT(track < _tracks.size(), "no such track");
        const ClipHead& head = _tracks[track].playing.current;
        return head.IsFinished(DurationOf(head));
    }

    bool SkeletonAnimator::IsFading() const {
        return eastl::any_of(_tracks.begin(), _tracks.end(), [](const Track& track) { return track.playing.IsFading(); });
    }

    bool SkeletonAnimator::IsMoving() const {
        return eastl::any_of(_tracks.begin(), _tracks.end(), [this](const Track& track) { return track.weight > 0.0f && track.playing.IsMoving(DurationOf(track.playing.current)); });
    }

    float SkeletonAnimator::DurationOf(const ClipHead& head) const {
        return head.clip ? _pose->Data().clips[*head.clip].duration : 0.0f;
    }

    Span<const SkeletonPassedEvent> SkeletonAnimator::Advance(float seconds) {
        _passed.clear();
        if (!(PositiveOrZero(seconds) > 0.0f)) {
            return {};
        }
        for (uint32_t index = 0; index < GetTrackCount(); ++index) {
            Track& track = _tracks[index];
            ClipFadeTrack& playing = track.playing;
            const ClipStep step = playing.current.Advance(seconds, DurationOf(playing.current));
            if (playing.current.clip && track.weight > 0.0f) {
                AppendPassed(index, *playing.current.clip, step);
            }
            if (playing.IsFading()) {
                playing.AdvanceOutgoing(seconds, DurationOf(playing.outgoing));
                playing.AdvanceFade(seconds);
            }
        }
        return {_passed.data(), _passed.size()};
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

    void SkeletonAnimator::Freeze(Track& track) {
        ComputeContent(track);
        track.frozen = _content;
    }

    void SkeletonAnimator::SampleContent(const ClipHead& head, const Track& track, Content& content) const {
        content.pose.ResetToSetup();
        content.shares.Clear();
        if (head.clip) {
            const SkeletonData& data = _pose->Data();
            SampleClip(data, data.clips[*head.clip], head.time, content.pose, 1.0f, {.boneMask = MaskSpan(track.mask), .shares = &content.shares});
        }
    }

    void SkeletonAnimator::ComputeContent(const Track& track) {
        const ClipFadeTrack& playing = track.playing;
        SampleContent(playing.current, track, _content);
        if (!playing.IsFading()) {
            return;
        }
        if (playing.isFromFrozen) {
            _from = track.frozen;
        } else {
            SampleContent(playing.outgoing, track, _from);
        }
        const float progress = playing.FadeProgress();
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
            const ClipHead& head = track.playing.current;
            if (track.playing.IsFading()) {
                ComputeContent(track);
                BlendPoseInto(*_pose, _content.pose, _content.shares, track.weight);
            } else if (head.clip) {
                SampleClip(data, data.clips[*head.clip], head.time, *_pose, track.weight, {.boneMask = MaskSpan(track.mask)});
            }
        }
        _pose->ComputeWorld();
    }

}  // namespace BECore
