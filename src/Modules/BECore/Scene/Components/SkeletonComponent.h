#pragma once

#include <BECore/Animation/AnimationFrameClass.h>
#include <BECore/Math/Affine2D.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Skeleton2D/SkeletonAnimator.h>
#include <BECore/Skeleton2D/SkeletonBatch.h>
#include <BECore/Skeleton2D/SkeletonPose.h>
#include <BECore/Skeleton2D/SkeletonResource.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Events/SkeletonEvents.h>
#include <cstdint>

namespace BECore {

    class SkeletonSpriteSet;
    class SkeletonSpriteSystem;

    namespace SceneEvents {
        struct SceneUpdateEvent;
    }  // namespace SceneEvents

    /// A layer of a `SkeletonComponent` over its base clip: a track over the others, which covers only its bones (`Skeleton2D/CLAUDE.md`, "Playing")
    struct SkeletonLayer {
        BE_CLASS(SkeletonLayer)

        BE_REFLECT_FIELD PoolString name;           ///< what code and events call the layer
        BE_REFLECT_FIELD Vector<PoolString> bones;  ///< the layer moves these bones and all below them; empty is every bone
        BE_REFLECT_FIELD PoolString clip;           ///< empty plays nothing
        BE_REFLECT_FIELD bool loop = true;
        BE_REFLECT_FIELD float speed = 1.0f;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 1)) float weight = 1.0f;  ///< how much of the layer covers what is below
    };

    /// How `SkeletonComponent::Play()` starts a clip
    struct SkeletonPlay {
        bool loop = true;
        float speed = 1.0f;
        Optional<float> fade;  ///< seconds of the cross-fade; none takes the component's `fade`
        bool restart = false;  ///< from the start even when the layer plays the clip already
    };

    /// What one track of a `SkeletonComponent` plays, as its field `state` shows it
    struct SkeletonTrackState {
        BE_CLASS(SkeletonTrackState)

        BE_REFLECT_FIELD PoolString track;  ///< the name of the layer; empty is the base
        BE_REFLECT_FIELD PoolString clip;   ///< empty while nothing plays
        BE_REFLECT_FIELD float time = 0.0f;
        BE_REFLECT_FIELD bool finished = false;
    };

    CORE_ENUM(SkeletonNameKind, uint8_t, Clip, Skin, Layer, Bone)

    /**
     * @brief Plays a `.skeleton.xml` at its node by game time and draws it in `OnDraw()` (`Skeleton2D/CLAUDE.md`, "The component")
     *
     * The skeleton's origin sits at the bottom centre of the node's unturned box, and the node's whole transform carries it. The fields are what
     * plays, so a reloaded skeleton goes on with them.
     */
    class SkeletonComponent : public IComponent {
        BE_CLASS(SkeletonComponent, ICON = bone, CATEGORY = animation)
    public:
        static constexpr float kDefaultFade = 0.2f;

        SkeletonComponent() = default;
        ~SkeletonComponent() override = default;

        void OnAttached() override;
        void OnDetached() override;
        void CollectAssets(Vector<PoolString>& assets) const override;
        void OnDraw() override;
        bool KeepsPlaceOnOriginShift() const override {
            return true;
        }
        void OnPropertyWritten(StringView field) override;
        void SaveRunState(ISerializer& serializer, RunStateNotes& notes) override;
        bool ReadRunState(IDeserializer& deserializer) override;
        void ApplyRunState(const IComponent& dumped) override;
        bool WantsInspectorWrites() const override {
            return true;
        }
        bool IsFieldSaved(StringView field) const override {
            return field != "state";
        }

        /// What `content_validate` says without loading the skeleton: names of the resource (clip, bone, skin) are the runtime's one error per name
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;

        /// Cross-fades the layer to @p clip. False, with nothing changed, for a layer there is none of and for a clip the loaded skeleton lacks; while
        /// none is loaded any name is taken
        BE_CPP_ONLY("a call carries no SkeletonPlay") bool Play(PoolString clip, const SkeletonPlay& options = {}, PoolString layer = {});

        /// Leaves the layer without a clip, fading to what is below over @p fade seconds (none: the component's `fade`)
        BE_FUNCTION bool Stop(PoolString layer = {}, Optional<float> fade = {});

        /// The weight of a layer over the base, which has none: false for the base too
        BE_FUNCTION bool SetLayerWeight(PoolString layer, float weight);

        /// Seeks the layer's clip, with no events; false without a skeleton or a clip on the layer
        BE_FUNCTION bool SetTime(float seconds, PoolString layer = {});

        /// Seconds into the layer's clip; 0 while nothing plays there
        BE_FUNCTION [[nodiscard]] float GetTime(PoolString layer = {}) const;

        /// The layer's clip does not loop and stands at its end
        BE_FUNCTION [[nodiscard]] bool IsFinished(PoolString layer = {}) const;

        /// The skeleton that plays: null before the first update, without a path and when it failed to load
        BE_CPP_ONLY("a call carries no SkeletonResource") [[nodiscard]] const IntrusivePtr<SkeletonResource>& GetResource() const {
            return _resource;
        }

        BE_CPP_ONLY("tools and tests: how often a draw skinned the vertices again") [[nodiscard]] uint32_t GetBuildCount() const {
            return _buildCount;
        }

        BE_REFLECT_FIELD PoolString _skeleton;       ///< the virtual path of a `.skeleton.xml` or `.skeleton.bin`; empty shows nothing
        BE_REFLECT_FIELD Vector<PoolString> _skins;  ///< over the default skin, which is always there; a later one wins
        BE_REFLECT_FIELD PoolString _clip;           ///< of the base track; empty plays nothing
        BE_REFLECT_FIELD bool _loop = true;
        BE_REFLECT_FIELD float _speed = 1.0f;
        BE_REFLECT_FIELD float _fade = kDefaultFade;  ///< seconds of a cross-fade that names none
        BE_REFLECT_FIELD Vector<SkeletonLayer> _layers;
        BE_REFLECT_FIELD AnimationFrameClass _frameClass = AnimationFrameClass::Interactive;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) Vector<SkeletonTrackState> _state;  ///< one per track, written while something plays; never saved

    protected:
        void OnEnabledChanged() override;

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& e);

        /// Loads the skeleton and makes the pose, the player and the builder, at the first update (the other components of the node may attach
        /// after this one) and again after a write of `skeleton`. False without a skeleton, or when it failed to load, which is said once
        bool Bind();
        void Unbind();

        /// The player over the pose with a track per layer, set up from the fields; made again when the list of layers changed (a player only gains tracks)
        void MakePlayer();

        /// Moves the tracks of the player to the times a run state gave, once
        void SeekKeptTimes();
        void ForgetKeptTime(uint32_t track);

        /// The masks and the weights of the layers
        void Configure();

        /// Plays or stops what the fields say for @p track (0 is the base, layer i is track i + 1); what plays it already goes on
        void ApplyClip(uint32_t track, float fade, bool restart);
        void ApplyClips(float fade, bool restart);
        void ApplySkins();

        /// The player's index of the layer called @p name
        [[nodiscard]] Optional<uint32_t> FindLayer(PoolString name) const;
        [[nodiscard]] Optional<uint32_t> RequireLayer(PoolString name);

        /// The passed events of a step as `SkeletonClipEventFired`s
        void EmitPassed(Span<const SkeletonPassedEvent> passed);
        void WriteState();

        /// One error per name, until the skeleton changes
        void ReportUnknown(SkeletonNameKind kind, PoolString name);

        /// The pose has to be made again, and a frame has to run for it
        void MarkChanged();

        /// What the vertices of the builder were made from, besides the pose and the skins: a change of those empties `_built`
        struct BuiltFrom {
            Affine2D placement;
            uint32_t bindCount = 0;  ///< of the sprite set: the textures of the runs are valid only until it is bound again
            [[nodiscard]] bool operator==(const BuiltFrom&) const = default;
        };

        struct Unknown {
            SkeletonNameKind kind = SkeletonNameKind::Clip;
            PoolString name;
        };

        // Declared in the order they are made: the builder points at the set and the pose, the player at the pose, and they go in reverse
        IntrusivePtr<SkeletonResource> _resource;
        SkeletonSpriteSystem* _system = nullptr;      // of the scene; owns the set
        const SkeletonSpriteSet* _sprites = nullptr;  // of `_system`, kept while the resource is
        Optional<SkeletonPose> _pose;
        Optional<SkeletonAnimator> _player;
        Optional<SkeletonBatchBuilder> _builder;
        Optional<BuiltFrom> _built;  // empty: the builder holds nothing that can be drawn again
        uint32_t _buildCount = 0;
        Vector<uint32_t> _skinIndices;
        Vector<SkeletonEvents::SkeletonClipEventFired> _emitting;
        Vector<Unknown> _reported;
        Vector<float> _keptTimes;   // of a run state: seconds into each track's clip, until a player takes them
        PoolString _boundSkeleton;  // the one last loaded or failed on: the inspector does not say which field it wrote
        bool _isPoseStale = false;
        bool _hasFailed = false;  // the skeleton did not load: not tried again before a write of `skeleton`
        bool _hasWarnedNoTransform = false;
    };

}  // namespace BECore
