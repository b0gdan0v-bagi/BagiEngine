#pragma once

#include <BECore/Animation/AnimationFrameClass.h>
#include <BECore/Clips/AnimationLayers.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Memory/Pooled.h>
#include <BECore/Model/ModelAnimator.h>
#include <BECore/Model/ModelPose.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Events/AnimationEvents.h>
#include <cstdint>

namespace BECore {

    namespace SceneEvents {
        struct SceneUpdateEvent;
    }  // namespace SceneEvents

    /// A layer of an AnimatorComponent over its base clip (`Model/CLAUDE.md`, "Playing")
    struct AnimatorLayer {
        BE_CLASS(AnimatorLayer)

        BE_REFLECT_FIELD PoolString name;            ///< what code and events call the layer
        BE_REFLECT_FIELD Vector<PoolString> joints;  ///< the layer moves these nodes of the model and all below them; empty is every node
        BE_REFLECT_FIELD PoolString clip;            ///< empty plays nothing
        BE_REFLECT_FIELD bool loop = true;
        BE_REFLECT_FIELD float speed = 1.0f;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 1)) float weight = 1.0f;  ///< how much of the layer covers what is below
    };

    /// A named moment of a clip: an AnimationEvents::AnimationClipEvent each time an AnimatorComponent plays past it
    struct AnimatorEvent {
        BE_CLASS(AnimatorEvent)

        BE_REFLECT_FIELD PoolString clip;
        BE_REFLECT_FIELD float time = 0.0f;  ///< seconds into the clip
        BE_REFLECT_FIELD PoolString event;

        [[nodiscard]] bool operator==(const AnimatorEvent&) const = default;
    };

    /// How AnimatorComponent::Play() starts a clip
    struct AnimatorPlay {
        bool loop = true;
        float speed = 1.0f;
        Optional<float> fade;  ///< seconds of the cross-fade; none takes the component's `fade`
        bool restart = false;  ///< from the start even when the layer plays the clip already
    };

    CORE_ENUM(AnimatorNameKind, uint8_t, Clip, Node, Layer)

    /**
     * @brief Plays the clips of the ModelRendererComponent of its node, by game time (`Scene/Spatial/CLAUDE.md`, "The animator")
     *
     * The fields are what plays: the calls below write them, so a swapped model goes on with them. A layer is named by AnimatorLayer::name,
     * the base by an empty name.
     */
    class AnimatorComponent : public IComponent {
        BE_CLASS(AnimatorComponent, ICON = play, CATEGORY = animation)
    public:
        BE_POOLED_SINGLE_THREAD(AnimatorComponent)

        static constexpr float kDefaultFade = 0.2f;

        AnimatorComponent() = default;
        ~AnimatorComponent() override = default;

        bool HasOnDraw() const override {
            return false;
        }
        void OnAttached() override;
        void OnDetached() override;
        void OnPropertyWritten(StringView field) override;
        bool WantsInspectorWrites() const override {
            return true;
        }
        void SaveRunState(ISerializer& serializer, RunStateNotes& notes) override;
        bool ReadRunState(IDeserializer& deserializer) override;
        void ApplyRunState(const IComponent& dumped) override;
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;

        /// Cross-fades the layer to @p clip. False, with nothing changed, for a layer there is none of and for a clip the model lacks
        BE_CPP_ONLY("a call carries no AnimatorPlay") bool Play(PoolString clip, const AnimatorPlay& options = {}, PoolString layer = {});

        /// Leaves the layer without a clip, fading to what is below over @p fade seconds (none: the component's `fade`)
        BE_FUNCTION bool Stop(PoolString layer = {}, Optional<float> fade = {});

        /// The weight of a layer over the base, which has none: false for the base too
        BE_FUNCTION bool SetLayerWeight(PoolString layer, float weight);

        /// Seeks the layer's clip, with no events; false without a model or a clip on the layer
        BE_FUNCTION bool SetTime(float seconds, PoolString layer = {});

        /// Seconds into the layer's clip; 0 while nothing plays there
        BE_FUNCTION [[nodiscard]] float GetTime(PoolString layer = {}) const;

        /// The layer's clip does not loop and stands at its end
        BE_FUNCTION [[nodiscard]] bool IsFinished(PoolString layer = {}) const;

        BE_REFLECT_FIELD PoolString _clip;  ///< of the base layer; empty plays nothing
        BE_REFLECT_FIELD bool _loop = true;
        BE_REFLECT_FIELD float _speed = 1.0f;
        BE_REFLECT_FIELD float _fade = kDefaultFade;  ///< seconds of a cross-fade that names none
        BE_REFLECT_FIELD Vector<AnimatorLayer> _layers;
        BE_REFLECT_FIELD Vector<AnimatorEvent> _events;
        BE_REFLECT_FIELD bool _rootMotion = false;  ///< the horizontal movement of the root moves the node instead of the pose
        BE_REFLECT_FIELD PoolString _rootNode;      ///< of the model; empty takes the topmost joint of the first skin
        BE_REFLECT_FIELD AnimationFrameClass _frameClass = AnimationFrameClass::Interactive;

    protected:
        void OnEnabledChanged() override;

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& e);

        [[nodiscard]] IntrusivePtr<ModelRendererComponent> FindRenderer() const;

        /// The player of the model the node shows now, made or made anew as needed; null without a model
        ModelAnimator* Bind();
        void Unbind();
        void Build();

        /// Moves the layers of the player to the times a run state gave, once
        void SeekKeptTimes();

        /// Puts into the player what a play does not carry: the layers with their masks and weights, the events, the root
        void Configure();
        void ConfigureEvents();

        /// Plays or stops what the fields say for @p layer; what plays it already goes on
        void ApplyClip(uint32_t layer, float fade, bool restart);

        [[nodiscard]] LayerClip ClipOf(uint32_t layer);

        /// The player's index of the layer called @p name
        [[nodiscard]] Optional<uint32_t> FindLayer(PoolString name) const;
        [[nodiscard]] Optional<uint32_t> RequireLayer(PoolString name);

        /// One error per name, until the model changes
        void ReportUnknown(AnimatorNameKind kind, PoolString name);

        /// The pose has to be made again, and a frame has to run for it
        void MarkChanged();

        void Walk(const Vec3& walked);
        void EmitPassed();

        IntrusivePtr<ModelRendererComponent> _renderer;  // the one the pose goes to
        IntrusivePtr<ModelResource> _resource;           // the player reads its data
        Optional<ModelAnimator> _player;
        ModelPose _pose;
        Vector<ModelPassedEvent> _passed;
        Vector<AnimationEvents::AnimationClipEvent> _emitting;
        Vector<AnimatorEvent> _configuredEvents;  // what the player has, so its warnings are not said at every write
        UnknownNames<AnimatorNameKind> _reported;
        KeptLayerTimes _keptTimes;
        uint32_t _loadCount = 0;  // of _renderer
        bool _isPoseStale = false;
        bool _hasWarnedNoRenderer = false;
    };

}  // namespace BECore
