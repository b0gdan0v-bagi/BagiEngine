#include "AnimationClip.h"

#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/ISerializer.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <Generated/AnimationClip.gen.hpp>
#include <cmath>

namespace BECore {

    namespace {

        /// @p value in @p low..@p high, or @p fallback when it is not a finite number
        float ClampFinite(float value, float low, float high, float fallback) {
            return std::isfinite(value) ? std::clamp(value, low, high) : fallback;
        }

        template <typename TEnum>
        TEnum ValidEnum(TEnum value, TEnum fallback) {
            return EnumUtils<TEnum>::ToString(value).empty() ? fallback : value;
        }

        void SanitizeKey(ClipKey& key, const ClipKey& defaults) {
            using namespace ClipLimits;
            key.time = ClampFinite(key.time, 0.0f, kMaxTime, defaults.time);
            key.ease = ValidEnum(key.ease, defaults.ease);
            key.value = ClampFinite(key.value, -kMaxValue, kMaxValue, defaults.value);
            key.valueY = ClampFinite(key.valueY, -kMaxValue, kMaxValue, defaults.valueY);
            key.valueZ = ClampFinite(key.valueZ, -kMaxValue, kMaxValue, defaults.valueZ);
        }

        void SanitizeTrack(ClipTrack& track) {
            const ClipKey defaults;
            if (track.keys.size() > ClipLimits::kMaxKeysPerTrack) {
                track.keys.resize(ClipLimits::kMaxKeysPerTrack);
            }
            for (ClipKey& key : track.keys) {
                SanitizeKey(key, defaults);
            }
            //-NoStd: keys at one time keep their written order (a step); one sort per loaded clip, never per frame
            eastl::stable_sort(track.keys.begin(), track.keys.end(), [](const ClipKey& left, const ClipKey& right) { return left.time < right.time; });
            track.kind = ValidEnum(track.kind, ClipTrackKind::Float);
        }

        void SanitizeEvent(ClipEventKey& event) {
            using namespace ClipLimits;
            event.time = ClampFinite(event.time, 0.0f, kMaxTime, 0.0f);
            event.value = ClampFinite(event.value, -kMaxValue, kMaxValue, 0.0f);
        }

        void SanitizeSubTrack(ClipSubTrack& subTrack) {
            using namespace ClipLimits;
            subTrack.kind = ValidEnum(subTrack.kind, ClipSubTrackKind::Clip);
            subTrack.start = ClampFinite(subTrack.start, 0.0f, kMaxTime, 0.0f);
            subTrack.length = ClampFinite(subTrack.length, 0.0f, kMaxTime, 0.0f);
            subTrack.volume = ClampFinite(subTrack.volume, 0.0f, 1.0f, 1.0f);
            // A speed outside the bounds is a mistake of the file, not a request for the nearest bound; the kinds that ignore it get 1 as well, so it is a number a text can write
            if (!IsValidSubTrackSpeed(subTrack.speed)) {
                subTrack.speed = 1.0f;
            }
        }

        /// A sub-track that plays nothing or names something that cannot be asked for: `Sanitize` drops it
        bool IsPlayableSubTrack(const ClipSubTrack& subTrack) {
            using namespace ClipLimits;
            if (subTrack.target.size() > kMaxTargetBytes) {
                return false;
            }
            switch (subTrack.kind) {
                case ClipSubTrackKind::Clip:
                    return !subTrack.clip.empty() && subTrack.clip.size() <= kMaxClipNameBytes;
                case ClipSubTrackKind::Particle:
                    return subTrack.length > 0.0f;
                case ClipSubTrackKind::Sound:
                    return !subTrack.target.empty();
            }
            return false;
        }

    }  // namespace

    float AnimationClip::Duration() const {
        float duration = 0.0f;
        for (const ClipTrack& track : tracks) {
            if (!track.keys.empty()) {
                duration = std::max(duration, track.keys.back().time);
            }
        }
        for (const ClipEventKey& event : events) {
            duration = std::max(duration, event.time);
        }
        for (const ClipSubTrack& subTrack : subTracks) {
            duration = std::max(duration, subTrack.kind == ClipSubTrackKind::Particle ? subTrack.start + subTrack.length : subTrack.start);
        }
        return duration;
    }

    void AnimationClip::Sanitize() {
        if (tracks.size() > ClipLimits::kMaxTracks) {
            tracks.resize(ClipLimits::kMaxTracks);
        }
        for (ClipTrack& track : tracks) {
            SanitizeTrack(track);
        }
        tracks.erase(eastl::remove_if(tracks.begin(), tracks.end(), [](const ClipTrack& track) { return track.keys.empty() || track.path.size() > ClipLimits::kMaxPathBytes; }), tracks.end());
        if (events.size() > ClipLimits::kMaxEvents) {
            events.resize(ClipLimits::kMaxEvents);
        }
        for (ClipEventKey& event : events) {
            SanitizeEvent(event);
        }
        events.erase(eastl::remove_if(events.begin(), events.end(), [](const ClipEventKey& event) { return event.name.empty() || event.name.size() > ClipLimits::kMaxEventNameBytes; }), events.end());
        //-NoStd: events at one time keep their written order; one sort per loaded clip, never per frame
        eastl::stable_sort(events.begin(), events.end(), [](const ClipEventKey& left, const ClipEventKey& right) { return left.time < right.time; });
        if (subTracks.size() > ClipLimits::kMaxSubTracks) {
            subTracks.resize(ClipLimits::kMaxSubTracks);
        }
        for (ClipSubTrack& subTrack : subTracks) {
            SanitizeSubTrack(subTrack);
        }
        subTracks.erase(eastl::remove_if(subTracks.begin(), subTracks.end(), [](const ClipSubTrack& subTrack) { return !IsPlayableSubTrack(subTrack); }), subTracks.end());
        repeat = std::clamp(repeat, 1, ClipLimits::kMaxRepeat);
        if (frameClass.has_value()) {
            frameClass = ValidEnum(*frameClass, AnimationFrameClass::FiniteEffect);
        }
    }

    AnimationClip AnimationClip::Sanitized() const {
        AnimationClip copy = *this;
        copy.Sanitize();
        return copy;
    }

}  // namespace BECore
