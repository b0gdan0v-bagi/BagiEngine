#pragma once

#include <BECore/Animation/AnimationFrameClass.h>
#include <BECore/Animation/Easing.h>
#include <BECore/Math/Color.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// The type of the field a track writes, which says which value fields of its keys are read
    CORE_ENUM(ClipTrackKind, uint8_t, Float, Bool, Color, Vec2)

    namespace ClipLimits {
        inline constexpr size_t kMaxTracks = 256;         ///< a clip file is content: more tracks than this is refused by the loader
        inline constexpr size_t kMaxKeysPerTrack = 4096;  ///< likewise per track
        inline constexpr size_t kMaxPathBytes = 256;      ///< the length of a track's path
        inline constexpr float kMaxTime = 86400.0f;       ///< seconds: a day, so that a time stays exact enough for a float
        inline constexpr float kMaxValue = 1.0e7f;        ///< the absolute value of a number of a key
        inline constexpr int32_t kMaxRepeat = 1'000'000;  ///< `AnimationClip::repeat`
    }  // namespace ClipLimits

    /// One key of a track: the value at `time`, and the curve of the stretch that starts here (`Clips/CLAUDE.md`)
    struct ClipKey {
        BE_CLASS(ClipKey)

        BE_REFLECT_FIELD float time = 0.0f;                 ///< seconds from the start of the clip
        BE_REFLECT_FIELD EaseType ease = EaseType::Linear;  ///< the curve from this key to the next one; the last key's is unused
        BE_REFLECT_FIELD float value = 0.0f;                ///< a `Float` track's value, the x of a `Vec2` track
        BE_REFLECT_FIELD float valueY = 0.0f;               ///< the y of a `Vec2` track
        BE_REFLECT_FIELD bool on = false;                   ///< a `Bool` track's value
        BE_REFLECT_FIELD Color color{255, 255, 255, 255};   ///< a `Color` track's value
    };

    /// The keys of one field, found by a reflection path below the node the clip plays on
    struct ClipTrack {
        BE_CLASS(ClipTrack)

        /// `[child/<name>/]*component/<Type>/<property path>` (`Clips/CLAUDE.md`, "Playing")
        BE_REFLECT_FIELD String path;
        BE_REFLECT_FIELD ClipTrackKind kind = ClipTrackKind::Float;
        BE_REFLECT_FIELD Vector<ClipKey> keys;
    };

    /**
     * @brief An animation as data: tracks of keys that write fields of the components below a node (`ClipPlayer.h` plays it).
     *
     * `Sanitize()` makes any values safe to play; the loader (`ClipLibrary.h`) sanitizes what it reads, a clip built in code is the
     * caller's to sanitize.
     */
    struct AnimationClip {
        BE_CLASS(AnimationClip)

        BE_REFLECT_FIELD Vector<ClipTrack> tracks;
        BE_REFLECT_FIELD int32_t repeat = 1;  ///< how many times the whole clip runs in a row
        BE_REFLECT_FIELD bool yoyo = false;   ///< every second run goes backwards
        BE_REFLECT_FIELD bool loop = false;   ///< runs until cancelled; `repeat` is then unused
        /// Not written: the class of the run, `DecorativeLoop` for `loop` and `FiniteEffect` otherwise (`Timeline::GetFrameClass`)
        BE_REFLECT_FIELD Optional<AnimationFrameClass> frameClass;

        /// The latest key time of any track: the length of one run
        [[nodiscard]] float Duration() const;

        /**
         * @brief Brings every field into its range, in place.
         *
         * A time or number that is not finite becomes its default and the others are clamped to `ClipLimits`; the keys of a track are
         * stable-sorted by time (equal times keep their order: a step); `repeat` is at least 1; a track with no key, or with a path past the
         * limit, is dropped (a cut path would write another field). Tracks and keys beyond the limits are cut off: the loader refuses such
         * a file before it gets here.
         */
        void Sanitize();

        /// A sanitized copy of this clip
        [[nodiscard]] AnimationClip Sanitized() const;
    };

}  // namespace BECore
