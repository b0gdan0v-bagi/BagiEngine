#pragma once

#include <BECore/Animation/ScopedTween.h>
#include <BECore/Clips/AnimationClip.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Scene/IComponent.h>

namespace BECore {

    /**
     * @brief Owns the playing of an `AnimationClip` on its node (`Clips/CLAUDE.md`, "The component")
     *
     * The clip is a config named by `clipName` or an `AnimationClip` written in the component's own `clip`; the name wins when it is not
     * empty. It plays on the node of the component and the nodes below it, as `PlayClip` plays it, through the tweens of `CoreManager`: the
     * component subscribes to no update. The handle is held by a `ScopedTween`, and `OnDetached` cancels it: the setters of the handle hold
     * the components a track names, which may include this one.
     */
    class AnimationPlayerComponent : public IComponent {
        BE_CLASS(AnimationPlayerComponent, ICON = play, CATEGORY = animation)
    public:
        /// The bounds of `speed` (a `range` takes numbers only, so the field's attribute writes the same two)
        static constexpr float kMinSpeed = 0.001f;
        static constexpr float kMaxSpeed = 100.0f;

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

        [[nodiscard]] bool WantsInspectorWrites() const override {
            return true;
        }

        /// Starts the clip from its beginning, ending one that plays. False, with one logged error and nothing started, when there is no clip to play
        BE_FUNCTION bool Play();

        /// Cancels the clip; the fields keep the value they had
        BE_FUNCTION void Stop();

        /// Moves the playing clip to @p seconds of its run (`TweenHandle::Seek`), writing at once; false when no clip plays
        BE_FUNCTION bool Seek(float seconds);

        /// Sets `speed` and the pace of the clip that plays; false, with nothing changed, for a value outside `kMinSpeed` to `kMaxSpeed` (NaN too)
        BE_FUNCTION bool SetSpeed(float speed);

        /// Seconds into the run (`TweenHandle::GetTime`): the duration once the clip has finished, 0 when none was played or it was stopped
        BE_FUNCTION float GetTime() const;

        /// True while a clip runs: played, not finished and not stopped
        BE_FUNCTION bool IsPlaying() const;

    protected:
        void OnEnabledChanged() override;

    private:
        /// The clip to play, made once and kept: the config read, or the embedded clip sanitized. Null, with one logged error, when there is none
        const AnimationClip* ResolveClip();

        ScopedTween _play;
        Optional<AnimationClip> _resolved;
    };

}  // namespace BECore
