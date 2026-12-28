#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief The play state of a preview with one clip at a time, over the first track of its animator
     *
     * The animator may be null, for a preview that has read nothing. Posing what the animator says is the preview's: after a `Select` or a
     * `Seek` that returned true.
     */
    struct ClipTransport {
        PoolString clipName;  ///< of the clip the person last had, found again after a reload
        bool isPlaying = true;
        bool isRestChosen = false;

        /// Plays @p clip of @p clips from its start, or stops for the rest pose; false, with nothing done, for an index that is no clip
        template <typename TAnimator, typename TClips>
        bool Select(TAnimator& animator, const TClips& clips, Optional<uint32_t> clip) {
            if (clip && *clip >= clips.size()) {
                return false;
            }
            isRestChosen = !clip;
            if (clip) {
                clipName = clips[*clip].name;
                animator.Play(0, {.clip = *clip, .restart = true});
            } else {
                animator.Stop(0);
            }
            return true;
        }

        template <typename TAnimator>
        void SetPlaying(TAnimator* animator, bool playing) {
            isPlaying = playing;
            if (const Optional<uint32_t> clip = GetClip(animator); playing && clip) {
                // Back to a loop after a seek: of the clip that plays already only the loop and the speed are taken
                animator->Play(0, {.clip = *clip});
            }
        }

        /// Pauses at @p seconds of the clip; false without a clip
        template <typename TAnimator>
        bool Seek(TAnimator* animator, float seconds) {
            const Optional<uint32_t> clip = GetClip(animator);
            if (!clip) {
                return false;
            }
            isPlaying = false;
            // A looping time wraps its end to its start, so a seek is made on a one-shot
            animator->Play(0, {.clip = *clip, .loop = false});
            animator->SetTime(0, seconds);
            return true;
        }

        template <typename TAnimator>
        [[nodiscard]] static Optional<uint32_t> GetClip(const TAnimator* animator) {
            return animator != nullptr ? animator->GetClip(0) : Optional<uint32_t>();
        }

        template <typename TAnimator>
        [[nodiscard]] static float GetTime(const TAnimator* animator) {
            return animator != nullptr ? animator->GetTime(0) : 0.0f;
        }
    };

}  // namespace BECore
