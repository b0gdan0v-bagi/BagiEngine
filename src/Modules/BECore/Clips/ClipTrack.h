#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>

namespace BECore {

    /// @p value when it is finite and above 0, else 0: what a speed, a fade, a weight and a time step of a clip player are kept to
    [[nodiscard]] float PositiveOrZero(float value);

    /// Where a clip of @p duration seconds is at @p time: a looping one wraps, a one-shot holds its ends
    [[nodiscard]] float ClipTime(double time, float duration, bool loop);

    /// What one step did to a playing clip, in seconds of the clip
    struct ClipStep {
        float from = 0.0f;
        float to = 0.0f;
        double length = 0.0;  // played, past the ends too
        double wraps = 0.0;   // how often a looping clip passed its end
        bool includesFrom = false;
    };

    /// The playing head of a track. It knows its clip by index only, so each call takes the duration of that clip
    struct ClipHead {
        Optional<uint32_t> clip;
        float time = 0.0f;
        float speed = 1.0f;
        bool loop = true;
        bool isAtStart = false;  // played and not stepped yet: an event at its very time is still to come

        /// Plays on by @p seconds, a finite number above 0; without a clip the step is empty
        ClipStep Advance(float seconds, float duration);

        /// Moves the clip to @p seconds by ClipTime(); nothing without a clip or for a time that is not finite
        void Seek(float seconds, float duration);

        /// The clip does not loop and stands at its end
        [[nodiscard]] bool IsFinished(float duration) const;

        /// Another Advance() can move the time
        [[nodiscard]] bool CanMove(float duration) const;
    };

    /**
     * @brief What one layer of a clip player plays: a clip and the cross-fade from what was there before it.
     *
     * What a fade mixes belongs to the owner: `current` comes in over `outgoing`, or, when the fade interrupted another one (`isFromFrozen`),
     * over the picture the owner kept when `freeze` asked for it.
     */
    struct ClipFadeTrack {
        ClipHead current;
        ClipHead outgoing;          // what a fade comes from while it goes on playing; without a clip, what is below
        float fadeDuration = 0.0f;  // 0: no fade
        float fadeElapsed = 0.0f;
        bool isFromFrozen = false;

        /**
         * @brief Starts a clip. Of the clip the track plays already, only the loop and the speed are taken unless `restart` asks for more, and a
         * fade that runs goes on.
         * @param playback `ModelPlayback`, `SkeletonPlayback` or another struct with their fields
         * @param freeze called when this fade interrupts another one, before any field of the track changes: the owner keeps what it shows now,
         * which it computes from this track
         */
        template <typename TPlayback>
        void Play(const TPlayback& playback, FunctionRef<void()> freeze) {
            const float speed = PositiveOrZero(playback.speed);
            if (current.clip == playback.clip && !playback.restart) {
                current.loop = playback.loop;
                current.speed = speed;
                return;
            }
            BeginFade(playback.fade, freeze);
            current = {.clip = playback.clip, .time = 0.0f, .speed = speed, .loop = playback.loop, .isAtStart = true};
        }

        /// Leaves the track without a clip, fading out over @p fade seconds; a fade out that runs is not started over, and a @p fade of 0 cuts it.
        /// @p freeze as in Play()
        void Stop(float fade, FunctionRef<void()> freeze);

        /// Steps the side a fade comes from; a kept picture stands, and the step is empty
        ClipStep AdvanceOutgoing(float seconds, float duration);

        /// Moves the fade on and ends it when its time is up; after the steps of both sides, which read it as it was before
        void AdvanceFade(float seconds);

        [[nodiscard]] bool IsFading() const {
            return fadeDuration > 0.0f;
        }

        /// How much of a running fade has passed, 0 to 1
        [[nodiscard]] float FadeProgress() const {
            return fadeElapsed / fadeDuration;
        }

        /// A fade runs or the current clip, of @p duration seconds, plays on
        [[nodiscard]] bool IsMoving(float duration) const {
            return IsFading() || current.CanMove(duration);
        }

    private:
        void BeginFade(float fade, FunctionRef<void()> freeze);
    };

}  // namespace BECore
