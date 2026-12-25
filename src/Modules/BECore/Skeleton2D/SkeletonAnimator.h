#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Skeleton2D/SkeletonData.h>
#include <BECore/Skeleton2D/SkeletonPose.h>
#include <BECore/Skeleton2D/SkeletonSampler.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// What `SkeletonAnimator::Play()` starts
    struct SkeletonPlayback {
        uint32_t clip = 0;  ///< into `SkeletonData::clips`
        bool loop = true;
        float speed = 1.0f;    ///< clip seconds per second; below 0 or not finite is 0
        float fade = 0.0f;     ///< seconds of the cross-fade from what the track shows; 0 cuts
        bool restart = false;  ///< from the start even when the track plays the clip already
    };

    /// An event of a clip that a step of `SkeletonAnimator::Advance()` passed
    struct SkeletonPassedEvent {
        uint32_t track = 0;
        uint32_t clip = 0;
        uint32_t eventIndex = 0;  ///< into `SkeletonClip::events`, for its values
        PoolString name;
    };

    /**
     * @brief Plays the clips of one skeleton on tracks: calls and time steps in, a `SkeletonPose` out (`Skeleton2D/CLAUDE.md`, "Playing").
     *
     * The 2D twin of `ModelAnimator`: pure, with no scene, no clock and one thread; the caller gives the step. Track 0 is the base and always
     * there; each added track is put over those before it. The sizes of everything are set by `AddTrack()`, so a steady `Advance()` and
     * `Evaluate()` allocate nothing.
     */
    class SkeletonAnimator {
    public:
        /// @param pose of a skeleton that passed `ValidateSkeleton`; it and its data outlive the animator, and `Evaluate()` writes it
        explicit SkeletonAnimator(SkeletonPose& pose);

        /// A track over the others, of weight 1 over every bone, playing nothing; its index
        uint32_t AddTrack();

        [[nodiscard]] uint32_t GetTrackCount() const {
            return static_cast<uint32_t>(_tracks.size());
        }

        /// How much of the track covers what is below, kept to 0 to 1
        void SetTrackWeight(uint32_t track, float weight);

        /// Keeps the track to the bones named @p bones and everything below them, also the slots on those bones; empty is every bone. The base track
        /// takes no mask. A track with a mask leaves the draw order to the tracks below
        void SetTrackMask(uint32_t track, Span<const PoolString> bones);

        /// Starts a clip. Of the clip the track plays already, only the loop and the speed are taken unless `restart` asks for more
        void Play(uint32_t track, const SkeletonPlayback& playback);

        /// Leaves the track without a clip, fading to what is below over @p fade seconds; a fade out that runs is not started over
        void Stop(uint32_t track, float fade = 0.0f);

        /// Moves the track's clip to @p time seconds: a looping one wraps it, a one-shot keeps it inside the clip. Reports no events
        void SetTime(uint32_t track, float time);

        /// The clip the track plays; none after `Stop()`, while it still fades out too
        [[nodiscard]] Optional<uint32_t> GetClip(uint32_t track) const;

        /// Seconds into the track's clip
        [[nodiscard]] float GetTime(uint32_t track) const;

        /// The track's clip does not loop and stands at its end
        [[nodiscard]] bool IsFinished(uint32_t track) const;

        /// Another `Advance()` can change what `Evaluate()` gives: a track of a weight above 0 plays a clip that is not finished, at a speed
        /// above 0, or fades (in or out)
        [[nodiscard]] bool IsMoving() const;

        /// A track is inside a cross-fade, to a clip or to none
        [[nodiscard]] bool IsFading() const;

        /**
         * @brief Plays on by @p seconds; a step that is not above 0, or not finite, does nothing.
         * @return the events this step passed, track by track and in time order; valid until the next call (`Skeleton2D/CLAUDE.md`, "Playing")
         */
        Span<const SkeletonPassedEvent> Advance(float seconds);

        /// The pose of this moment: the setup pose, every track over it in order, then the world maps
        void Evaluate();

    private:
        struct Playing {
            Optional<uint32_t> clip;
            float time = 0.0f;
            float speed = 1.0f;
            bool loop = true;
            bool isAtStart = false;  // played and not stepped yet: an event at its very time is still to come
        };

        /// What one step did to a track's clip, in seconds of the clip
        struct ClipStep {
            float from = 0.0f;
            float to = 0.0f;
            double length = 0.0;  // played, past the ends too
            double wraps = 0.0;   // how often a looping clip passed its end
            bool includesFrom = false;
        };

        /// What a track puts over what is below: the values and how much of each channel they cover
        struct Content {
            explicit Content(const SkeletonData& data) : pose(data), shares(data) {}

            SkeletonPose pose;
            SkeletonChannelShares shares;
        };

        struct Track {
            explicit Track(const SkeletonData& data) : frozen(data) {}

            Playing current;
            Playing outgoing;   // what a fade comes from while it goes on playing
            Content frozen;     // what a fade comes from when it interrupted another one
            Vector<bool> mask;  // empty: every bone
            float weight = 1.0f;
            float fadeDuration = 0.0f;  // 0: no fade
            float fadeElapsed = 0.0f;
            bool isFromFrozen = false;
        };

        ClipStep AdvanceClip(Playing& playing, float seconds) const;
        void AppendPassed(uint32_t track, uint32_t clip, const ClipStep& step);
        void BeginFade(Track& track, float fade);
        void SampleContent(const Playing& playing, const Track& track, Content& content) const;
        void ComputeContent(const Track& track);

        SkeletonPose* _pose;
        Vector<Track> _tracks;
        Vector<SkeletonPassedEvent> _passed;
        Vector<uint32_t> _indices;         // scratch of AppendPassed()
        uint32_t _maxClipEvents = 0;       // the most events one clip has
        Content _content;                  // result of ComputeContent()
        Content _from;                     // scratch of ComputeContent(): the side a fade comes from
        SkeletonChannelShares _shareOfTo;  // scratch of ComputeContent(): how much of the incoming side each channel takes
    };

}  // namespace BECore
