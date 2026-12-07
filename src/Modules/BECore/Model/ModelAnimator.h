#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Model/ModelData.h>
#include <BECore/Model/ModelPose.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// The first clip of @p model named @p name
    [[nodiscard]] Optional<uint32_t> FindClip(const ModelData& model, PoolString name);

    /// The topmost joint of the first skin of @p model, where root motion is usually taken from; none without a skin
    [[nodiscard]] Optional<uint32_t> FindRootJoint(const ModelData& model);

    /// A named moment of a clip, for ModelAnimator::SetEvents()
    struct ModelClipEvent {
        uint32_t clip = 0;  ///< into ModelData::clips
        float time = 0.0f;  ///< seconds into the clip
        PoolString name;
    };

    /// A ModelClipEvent that a step of ModelAnimator::Advance() passed
    struct ModelPassedEvent {
        uint32_t layer = 0;
        uint32_t clip = 0;
        PoolString name;
    };

    /// What ModelAnimator::Play() starts
    struct ModelPlayback {
        uint32_t clip = 0;  ///< into ModelData::clips
        bool loop = true;
        float speed = 1.0f;    ///< clip seconds per second; below 0 or not finite is 0
        float fade = 0.0f;     ///< seconds of the cross-fade from what the layer shows; 0 cuts
        bool restart = false;  ///< from the start even when the layer plays the clip already
    };

    /**
     * @brief Plays the clips of one model in layers: calls and time steps in, a ModelPose out (`Model/CLAUDE.md`, "Playing").
     *
     * Pure: no scene, no service, one thread. Layer 0 is the base and always there; each added layer is put over those before it. A steady
     * Advance() and Evaluate() allocate nothing.
     */
    class ModelAnimator {
    public:
        /// @param model outlives the player
        explicit ModelAnimator(const ModelData& model);

        /// A layer over the others, of weight 1 over every node, playing nothing; its index
        uint32_t AddLayer();

        [[nodiscard]] uint32_t GetLayerCount() const {
            return static_cast<uint32_t>(_layers.size());
        }

        /// How much of the layer covers what is below, kept to 0 to 1
        void SetLayerWeight(uint32_t layer, float weight);

        /// Keeps the layer to the nodes named @p joints and everything below them; empty is every node. The base layer takes no mask
        void SetLayerMask(uint32_t layer, Span<const PoolString> joints);

        /// Starts a clip. Of the clip the layer plays already, only the loop and the speed are taken unless `restart` asks for more
        void Play(uint32_t layer, const ModelPlayback& playback);

        /// Leaves the layer without a clip, fading to what is below over @p fade seconds
        void Stop(uint32_t layer, float fade = 0.0f);

        /// Moves the layer's clip to @p time seconds: a looping one wraps it, a one-shot keeps it inside the clip
        void SetTime(uint32_t layer, float time);

        /// The clip the layer plays; none after Stop(), while it still fades out too
        [[nodiscard]] Optional<uint32_t> GetClip(uint32_t layer) const;

        /// Seconds into the layer's clip
        [[nodiscard]] float GetTime(uint32_t layer) const;

        /// The layer's clip does not loop and stands at its end
        [[nodiscard]] bool IsFinished(uint32_t layer) const;

        [[nodiscard]] bool IsFading(uint32_t layer) const;

        /// Another Advance() can change what Evaluate() gives: in a layer of a weight above 0 a fade runs or a clip plays on
        [[nodiscard]] bool IsMoving() const;

        /// Replaces the events. One whose time is outside its clip never fires and is a warning here
        void SetEvents(Span<const ModelClipEvent> events);

        /// Takes the horizontal movement of node @p node out of the pose and gives it back from Advance(); none, as at the start, leaves it
        void SetRootMotion(Optional<uint32_t> node);

        /**
         * @brief Plays on by @p seconds; a step that is not above 0, or not finite, does nothing.
         * @param passed the events of this step are appended to it (`Model/CLAUDE.md`, "Playing")
         * @return how far the model walked: along X and Z of the model, 0 without root motion
         */
        Vec3 Advance(float seconds, Vector<ModelPassedEvent>* passed = nullptr);

        /// The pose of this moment, whatever @p pose held
        void Evaluate(ModelPose& pose);

    private:
        struct Track {
            Optional<uint32_t> clip;
            float time = 0.0f;
            float speed = 1.0f;
            bool loop = true;
            bool isAtStart = false;  // played and not stepped yet: an event at its very time is still to come
        };

        /// What one step did to a track, in seconds of its clip
        struct ClipStep {
            float from = 0.0f;
            float to = 0.0f;
            double length = 0.0;  // played, past the ends too
            double wraps = 0.0;   // how often a looping clip passed its end
            bool includesFrom = false;
        };

        /// What a layer puts over what is below it: where a share is 0, that shows through and goes on moving
        struct Content {
            ModelPose pose;
            Vector<ModelBlendWeights> shares;
        };

        struct Layer {
            Track current;
            Track outgoing;     // what a fade comes from while it goes on playing; without a clip, what is below
            Content frozen;     // what a fade comes from when it interrupted another one
            Vector<bool> mask;  // empty: every node
            float weight = 1.0f;
            float fadeDuration = 0.0f;  // 0: no fade
            float fadeElapsed = 0.0f;
            bool isFromFrozen = false;
        };

        ClipStep AdvanceTrack(Track& track, float seconds) const;
        void AppendPassed(uint32_t layer, uint32_t clip, const ClipStep& step, Vector<ModelPassedEvent>& passed) const;
        void HoldRoot(ModelPose& pose) const;
        [[nodiscard]] Vec3 RootMotion(const Track& track, const ClipStep& step) const;
        void BeginFade(Layer& layer, float fade);
        void ComputeContent(const Layer& layer);
        void SampleContent(const Track& track, Content& content) const;

        const ModelData* _model;
        Vector<Layer> _layers;
        Vector<ModelClipEvent> _events;  // by time, those of one time in the order they were given
        Optional<uint32_t> _rootNode;    // set: root motion is on
        Content _content;                // scratch of ComputeContent()
        Content _outgoing;               // scratch of ComputeContent()
        ModelPose _layerPose;            // scratch of Evaluate()
    };

}  // namespace BECore
