#pragma once

#include <BECore/Model/ModelData.h>
#include <BECore/Model/ModelPose.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// The first clip of @p model named @p name
    [[nodiscard]] Optional<uint32_t> FindClip(const ModelData& model, PoolString name);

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

        /// Plays on by @p seconds; a step that is not above 0, or not finite, does nothing
        void Advance(float seconds);

        /// The pose of this moment, whatever @p pose held
        void Evaluate(ModelPose& pose);

    private:
        struct Track {
            Optional<uint32_t> clip;
            float time = 0.0f;
            float speed = 1.0f;
            bool loop = true;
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

        void AdvanceTrack(Track& track, float seconds) const;
        void BeginFade(Layer& layer, float fade);
        void ComputeContent(const Layer& layer);
        void SampleContent(const Track& track, Content& content) const;

        const ModelData* _model;
        Vector<Layer> _layers;
        Content _content;      // scratch of ComputeContent()
        Content _outgoing;     // scratch of ComputeContent()
        ModelPose _layerPose;  // scratch of Evaluate()
    };

}  // namespace BECore
