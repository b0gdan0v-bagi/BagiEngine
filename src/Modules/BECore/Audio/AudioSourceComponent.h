#pragma once

#include <BECore/Audio/AudioClip.h>
#include <BECore/Audio/AudioTypes.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Resource/ResourceHandle.h>
#include <BECore/Scene/IComponent.h>

namespace BECore {

    namespace InputEvents {
        struct ActionEvent;
    }  // namespace InputEvents

    namespace SceneEvents {
        struct SceneUpdateEvent;
    }  // namespace SceneEvents

    /**
     * @brief A sound of a scene node: holds one clip, loaded when the component is attached, and plays it on CoreManager::GetAudio().
     *
     * Plays when asked (Play()), when an InputEvents::ActionEvent of `_playAction` comes while its scene is active, and with `_playOnStart`
     * at the first update of its scene as the active one (every loaded scene attaches its components, so not at attach). Play() while it
     * plays starts another voice and the earlier one keeps playing; Stop() and IsPlaying() are about the latest. An action starts it once a
     * frame however often it comes: several bodies of one hit send it together, and the same sound started together is only louder. Disabling
     * the component calls Stop() and enabling does not start it again.
     */
    class AudioSourceComponent : public IComponent {
        BE_CLASS(AudioSourceComponent, ICON = volume - 2, CATEGORY = audio)
    public:
        AudioSourceComponent() = default;
        ~AudioSourceComponent() override = default;
        bool HasOnDraw() const override {
            return false;
        }

        BE_REFLECT_FIELD BE_FIELD_ATTRS(asset(Sound)) PoolString _clip;  ///< the path of a .wav, .ogg or .flac
        BE_REFLECT_FIELD AudioBus _bus = AudioBus::Sfx;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 1)) float _volume = 1.0f;
        BE_REFLECT_FIELD bool _playOnStart = false;
        BE_REFLECT_FIELD PoolString _playAction;  ///< an InputEvents::ActionEvent of this name plays the clip; empty is none

        void OnAttached() override;
        void CollectAssets(Vector<PoolString>& assets) const override;
        void OnPropertyWritten(StringView field) override;

        BE_FUNCTION void Play();
        BE_FUNCTION void Stop();

        BE_FUNCTION [[nodiscard]] bool IsPlaying() const;

        /// Loads `_clip` again: after its file changed under the same path, once the old clip was evicted from the resource cache
        BE_CPP_ONLY("engine: OnPropertyWritten() and the Generate panel") void ReloadClip() {
            LoadClip();
        }

        /// The clip that plays: null before the component is attached; a failed clip when `_clip` names nothing playable
        BE_CPP_ONLY("a call carries no AudioClip") [[nodiscard]] const AudioClip* GetLoadedClip() const {
            return _loaded.Get();
        }

    protected:
        void OnEnabledChanged() override;

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& e);
        void OnAction(const InputEvents::ActionEvent& e);
        void LoadClip();

        ResourceHandle<AudioClip> _loaded;
        PoolString _loadedPath;  ///< the `_clip` that `_loaded` was loaded for: an edit in the inspector loads again
        AudioHandle _handle;
        uint64_t _actionFrame = 0;  ///< the FrameArena frame in which the action last played; frames count from 1
        bool _started = false;      ///< `_playOnStart` was served
    };

}  // namespace BECore
