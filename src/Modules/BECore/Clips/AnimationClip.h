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

    /// What a track writes, which says which value fields of its keys are read: a field of the type of that name, and for `Rotation` a `Quat`
    /// field from three angles in degrees. New values go at the end: a cooked clip holds the number
    CORE_ENUM(ClipTrackKind, uint8_t, Float, Bool, Color, Vec2, Rotation)

    namespace ClipLimits {
        inline constexpr size_t kMaxTracks = 256;         ///< a clip file is content: more tracks than this is refused by the loader
        inline constexpr size_t kMaxKeysPerTrack = 4096;  ///< likewise per track
        inline constexpr size_t kMaxPathBytes = 256;      ///< the length of a track's path
        inline constexpr float kMaxTime = 86400.0f;       ///< seconds: a day, so that a time stays exact enough for a float
        inline constexpr float kMaxValue = 1.0e7f;        ///< the absolute value of a number of a key
        inline constexpr int32_t kMaxRepeat = 1'000'000;  ///< `AnimationClip::repeat`
        inline constexpr size_t kMaxEvents = 256;         ///< `AnimationClip::events`
        inline constexpr size_t kMaxSubTracks = 32;       ///< `AnimationClip::subTracks`
        inline constexpr size_t kMaxEventNameBytes = 64;
        inline constexpr size_t kMaxClipNameBytes = 256;  ///< the config name of a nested clip
        inline constexpr size_t kMaxTargetBytes = 256;    ///< the length of a sub-track's `target`
        inline constexpr size_t kMaxProblemBytes = 512;   ///< a message of a refused clip file: it quotes the file's text and ends up in a log line
        /// The bounds of a sub-track's `speed`; `AnimationPlayerComponent`'s `speed` has the same
        inline constexpr float kMinSubTrackSpeed = 0.001f;
        inline constexpr float kMaxSubTrackSpeed = 100.0f;

        /// Whether @p speed is a number within the bounds (NaN is not): the one test of the sanitizer, the loader and the player
        [[nodiscard]] constexpr bool IsValidSubTrackSpeed(float speed) {
            return speed >= kMinSubTrackSpeed && speed <= kMaxSubTrackSpeed;
        }
        /// A clip played by a component is depth 0, a clip it names in a sub-track depth 1; a deeper one is not played
        inline constexpr size_t kMaxNestingDepth = 4;
        /// Every nested clip bound in one play, so that a fan-out and a clip that names itself are cut by the same counter
        inline constexpr size_t kMaxNestedPerPlay = 64;
    }  // namespace ClipLimits

    /// One key of a track: the value at `time`, and the curve of the stretch that starts here (`Clips/CLAUDE.md`)
    struct ClipKey {
        BE_CLASS(ClipKey)

        BE_REFLECT_FIELD float time = 0.0f;                 ///< seconds from the start of the clip
        BE_REFLECT_FIELD EaseType ease = EaseType::Linear;  ///< the curve from this key to the next one; the last key's is unused
        BE_REFLECT_FIELD float value = 0.0f;                ///< a `Float` track's value, the x of a `Vec2` track, the degrees about X of a `Rotation` track
        BE_REFLECT_FIELD float valueY = 0.0f;               ///< the y of a `Vec2` track, the degrees about Y of a `Rotation` track
        BE_REFLECT_FIELD float valueZ = 0.0f;               ///< the degrees about Z of a `Rotation` track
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

    /// A named moment of the clip: `AnimationEvents::ClipEvent` (`ClipEvents.h`) is sent when the clip's time passes it (`Clips/CLAUDE.md`, "Events")
    struct ClipEventKey {
        BE_CLASS(ClipEventKey)

        BE_REFLECT_FIELD String name;         ///< what a subscriber tells the event by; never empty
        BE_REFLECT_FIELD float time = 0.0f;   ///< seconds from the start of the clip
        BE_REFLECT_FIELD float value = 0.0f;  ///< a number the event carries
    };

    /// What a sub-track plays. New values go at the end: a cooked clip holds the number
    CORE_ENUM(ClipSubTrackKind, uint8_t, Clip, Particle, Sound)

    /// Something played inside this clip from `start`: another clip (a config name, never the clip itself), a particle effect on a stretch of
    /// the time line or a sound (`Clips/CLAUDE.md`, "Nested clips", "Particle sub-tracks", "Sound sub-tracks")
    struct ClipSubTrack {
        BE_CLASS(ClipSubTrack)

        BE_REFLECT_FIELD ClipSubTrackKind kind = ClipSubTrackKind::Clip;
        BE_REFLECT_FIELD String clip;         ///< `Clip` only: the config name of the nested clip (the key of `LoadClip`), never empty
        BE_REFLECT_FIELD float start = 0.0f;  ///< seconds of this clip's time line at which it starts, for every kind
        BE_REFLECT_FIELD float speed = 1.0f;  ///< `Clip` only: nested clip seconds per second, `kMinSubTrackSpeed` to `kMaxSubTrackSpeed`
        /// `Particle`: the node that holds the emitter, `child/<name>[/child/<name>]*` below the root the clip plays on, empty for the root itself.
        /// `Sound`: the path of the sound file, as `AudioSourceComponent::clip` has it; never empty
        BE_REFLECT_FIELD String target;
        BE_REFLECT_FIELD float length = 0.0f;  ///< `Particle` only: the seconds the effect plays, above 0
        BE_REFLECT_FIELD float volume = 1.0f;  ///< `Sound` only: 0 to 1, a linear trim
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
        BE_REFLECT_FIELD Vector<ClipEventKey> events;
        BE_REFLECT_FIELD Vector<ClipSubTrack> subTracks;
        BE_REFLECT_FIELD int32_t repeat = 1;  ///< how many times the whole clip runs in a row
        BE_REFLECT_FIELD bool yoyo = false;   ///< every second run goes backwards
        BE_REFLECT_FIELD bool loop = false;   ///< runs until cancelled; `repeat` is then unused
        /// Not written: the class of the run, `DecorativeLoop` for `loop` and `FiniteEffect` otherwise (`Timeline::GetFrameClass`)
        BE_REFLECT_FIELD Optional<AnimationFrameClass> frameClass;

        /// The latest key time of any track, event, sub-track `start` and end of a particle stretch: the length of one run **without** the nested
        /// clips, whose own length is known only when they are read (the player's timeline is as long as the latest end)
        [[nodiscard]] float Duration() const;

        /**
         * @brief Brings every field into its range, in place.
         *
         * A time or number that is not finite becomes its default and the others are clamped to `ClipLimits`; the keys of a track are
         * stable-sorted by time (equal times keep their order: a step); `repeat` is at least 1; a track with no key, or with a path past the
         * limit, is dropped (a cut path would write another field). Tracks and keys beyond the limits are cut off: the loader refuses such
         * a file before it gets here. Events are stable-sorted by time; an event with an empty or too long name is dropped, and so is a
         * sub-track with a too long `target`, a `Clip` with an empty or too long clip name, a `Particle` whose `length` is not above 0 and a
         * `Sound` with no `target`. A `speed` outside its bounds becomes 1, in a sub-track of any kind; `length` is clamped, a `volume` that is not finite is 1.
         */
        void Sanitize();

        /// A sanitized copy of this clip
        [[nodiscard]] AnimationClip Sanitized() const;
    };

}  // namespace BECore
