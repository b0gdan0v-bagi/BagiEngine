#pragma once

#include <BECore/Clips/AnimationClip.h>
#include <BECore/Clips/ClipMixer.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Scene/IComponent.h>

namespace BECore {

    /**
     * @brief Owns the playing of an `AnimationClip` on its node (`Clips/CLAUDE.md`, "The component")
     *
     * The clip is a config named by `clipName` or an `AnimationClip` written in the component's own `clip`; the name wins when it is not
     * empty. It plays on the node of the component and the nodes below it through the tweens of `CoreManager`: the component subscribes to
     * no update.
     *
     * Every clip is a **layer** of one `ClipMixer` the component holds for its whole life. Its own clip is the layer with the empty name; the
     * layer methods start other clips (a config stem) next to it at a weight. `OnDetached` and a disable call `Clear()` on the mixer and keep
     * the pointer: the setters of a layer hold the components a track names, which may include this one, and `Clear()` is what frees them.
     */
    class AnimationPlayerComponent : public IComponent {
        BE_CLASS(AnimationPlayerComponent, ICON = play, CATEGORY = animation)
    public:
        /// The bounds of `speed` (a `range` takes numbers only, so the field's attribute writes the same two)
        static constexpr float kMinSpeed = ClipLimits::kMinSubTrackSpeed;
        static constexpr float kMaxSpeed = ClipLimits::kMaxSubTrackSpeed;

        /// The stem of `config/<name>.xml` of a clip; read at the first `Play` and kept until this field or `clip` is written
        BE_REFLECT_FIELD PoolString _clipName;
        /// A clip written in the node file; used when `clipName` is empty
        BE_REFLECT_FIELD AnimationClip _clip;
        BE_REFLECT_FIELD bool _playOnStart = true;  ///< `Play()` when the component is attached and enabled
        /// Clip seconds per second of game time, from `kMinSpeed` to `kMaxSpeed`
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0.001, 100)) float _speed = 1.0f;

        void OnAttached() override;
        void OnDetached() override;
        void OnPropertyWritten(StringView field) override;
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;
        void SaveRunState(ISerializer& serializer, RunStateNotes& notes) override;
        bool ReadRunState(IDeserializer& deserializer) override;
        void ApplyRunState(const IComponent& dumped) override;

        [[nodiscard]] bool WantsInspectorWrites() const override {
            return true;
        }

        /// Starts the component's own clip (the layer "") at weight 1 from its beginning, replacing one that plays; the other layers are left alone.
        /// It becomes the primary layer. False, with one logged error and nothing started, when there is no clip to play
        BE_FUNCTION bool Play();

        /// Removes every layer; the fields keep the value they had
        BE_FUNCTION void Stop();

        /// Moves the primary layer's clip to @p seconds of its run (`TweenHandle::Seek`), writing at once; false when it does not play
        BE_FUNCTION bool Seek(float seconds);

        /// Sets `speed` and the pace of every clip that plays (and of those started later); false, with nothing changed, for a value outside
        /// `kMinSpeed` to `kMaxSpeed` (NaN too)
        BE_FUNCTION bool SetSpeed(float speed);

        /// Seconds into the run of the primary layer (`TweenHandle::GetTime`): the duration once its clip has finished, 0 without one
        BE_FUNCTION float GetTime() const;

        /// True while the clip of any layer runs: played, not finished and not removed
        BE_FUNCTION bool IsPlaying() const;

        /// Starts the clip @p name (a config stem; empty is the component's own clip) as a layer at @p weight, replacing the layer of that name
        /// and leaving the weights of the others. It makes no primary layer. False, with one logged error naming the node and nothing started,
        /// when the clip cannot be had, @p weight is not in 0..1, or the mixer holds `ClipMixer::kMaxLayers` layers
        BE_FUNCTION bool PlayLayer(PoolString name, float weight);

        /// `ClipMixer::SetWeight` of the layer @p name; false for a name that has no layer or a weight outside 0..1
        BE_FUNCTION bool SetLayerWeight(PoolString name, float weight);

        /// Moves the weight of the layer @p name to @p weight in @p seconds of game time, linear (`ClipMixer::Fade`); false as `SetLayerWeight`
        BE_FUNCTION bool FadeLayer(PoolString name, float weight, float seconds);

        /// Removes the layer @p name at once: its fields take the blend of the others, or keep their value when none is left; false without one
        BE_FUNCTION bool StopLayer(PoolString name);

        /// The weight of the layer @p name, 0 for a layer that is not there
        BE_FUNCTION float GetLayerWeight(PoolString name) const;

        /// Starts the clip @p name as a layer at weight 0 (as `PlayLayer`) and cross-fades to it over @p seconds, linear (`ClipMixer::CrossFade`):
        /// every other layer fades out and is removed at the end. It becomes the primary layer. False as `PlayLayer`
        BE_FUNCTION bool CrossFade(PoolString name, float seconds);

    protected:
        void OnEnabledChanged() override;

    private:
        struct NamedLayer {
            PoolString name;
            IntrusivePtr<ClipLayer> layer;
        };

        /// What a run state holds of a layer
        struct KeptLayer {
            PoolString name;
            float weight = 0.0f;
            float time = 0.0f;  ///< `TweenHandle::GetTime`
            bool primary = false;
        };

        /// The component's own clip, made once and kept: the config read, or the embedded clip sanitized. Null, with one logged error, when there is none
        const AnimationClip* ResolveClip();
        /// Starts @p name as a layer at @p weight in place of the one of that name; null, with one logged error and nothing changed, when it cannot
        IntrusivePtr<ClipLayer> StartLayer(PoolString name, float weight);
        [[nodiscard]] ClipLayer* FindLayer(PoolString name) const;
        /// The handle of the primary layer, null when it is gone
        [[nodiscard]] TweenHandle* PrimaryHandle() const;
        /// Drops the entries of layers that the mixer removed (a cross-fade does it at its end)
        void ForgetRemovedLayers();

        IntrusivePtr<ClipMixer> _mixer;  ///< made at the first layer and never reset: see the class comment
        Vector<NamedLayer> _layers;
        IntrusivePtr<ClipLayer> _primary;
        Optional<AnimationClip> _resolved;
        Vector<KeptLayer> _keptLayers;  ///< what a detached component of a dump read
    };

}  // namespace BECore
