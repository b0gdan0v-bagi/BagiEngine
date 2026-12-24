#include "BindingUi.h"

#include <BECore/Audio/AudioLevels.h>
#include <BECore/Audio/AudioManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Lifecycle/AppLifecycle.h>
#include <BECore/Reflection/StrictText.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIThemes.h>
#include <BECore/UI/UIValueText.h>
#include <BECore/UI/UIVars.h>
#include <BECore/UI/UIWindows.h>
#include <Events/InputEvents.h>
#include <Generated/BindingUi.gen.hpp>

namespace BECore {

    namespace {

        /// Shows or hides the element in every canvas of @p node and below it; true when a canvas has it
        bool ShowElements(const SceneNode& node, PoolString element, bool visible) {
            bool found = false;
            if (const auto canvas = node.GetComponent<UICanvasComponent>()) {
                if (const UIElement* shown = canvas->GetRoot().FindByName(element)) {
                    found = true;
                    // Every write lays the canvas out again, also one of what it says already
                    if (shown->style.visible != visible) {
                        canvas->SetElementVisible(element, visible);
                    }
                }
            }
            for (const auto& child : node.GetChildren()) {
                found |= ShowElements(*child, element, visible);
            }
            return found;
        }

    }  // namespace

    void BindingUi::Reset(StringView documentName) {
        _documentName.assign(documentName.data(), documentName.size());
        _missingCanvases.clear();
        _missingElements.clear();
        _unknownLevels.clear();
        _badValues.clear();
        _unknownThemes.clear();
    }

    void BindingUi::Refresh() {
        const UIThemes& themes = CoreManager::GetUIThemes();
        _theme = themes.GetThemes().empty() ? PoolString{} : themes.GetTheme();
        const AudioSettings& audio = CoreManager::GetAudio().GetSettings();
        const AudioLevel& sfx = audio.LevelOf(AudioBus::Sfx);
        const AudioLevel& music = audio.LevelOf(AudioBus::Music);
        const AudioLevel& interface = audio.LevelOf(AudioBus::Ui);
        _masterVolume = audio._master._volume;
        _sfxVolume = sfx._volume;
        _musicVolume = music._volume;
        _uiVolume = interface._volume;
        _masterMuted = audio._master._muted;
        _sfxMuted = sfx._muted;
        _musicMuted = music._muted;
        _uiMuted = interface._muted;
    }

    void BindingUi::SetCanvasVisible(PoolString node, bool visible) {
        Scene* scene = _owner != nullptr ? _owner->TryGetScene() : nullptr;
        if (scene == nullptr || UICanvasComponent::SetVisibleByName(*scene, node, visible) || !_missingCanvases.insert(node).second) {
            return;
        }
        LOG_WARNING("Bindings '{}': SetCanvasVisible: the scene has no canvas on a node '{}'", _documentName, node.ToStringView());
    }

    void BindingUi::SetElementVisible(PoolString element, bool visible) {
        Scene* scene = _owner != nullptr ? _owner->TryGetScene() : nullptr;
        if (scene == nullptr || ShowElements(scene->GetRootNode(), element, visible) || !_missingElements.insert(element).second) {
            return;
        }
        LOG_WARNING("Bindings '{}': SetElementVisible: no canvas of the scene has an element '{}'", _documentName, element.ToStringView());
    }

    void BindingUi::SetElementState(PoolString element, PoolString state, bool on) {
        Scene* scene = _owner != nullptr ? _owner->TryGetScene() : nullptr;
        if (scene == nullptr || UICanvasComponent::SetElementStateByName(*scene, element, state, on) || !_missingElements.insert(element).second) {
            return;
        }
        LOG_WARNING("Bindings '{}': SetElementState: no canvas of the scene has an element '{}'", _documentName, element.ToStringView());
    }

    void BindingUi::SetVar(PoolString name, PoolString value) {
        CoreManager::GetUIVars().Set(name, value.ToStringView());
    }

    void BindingUi::SetVarBool(PoolString name, bool value) {
        CoreManager::GetUIVars().Set(name, value);
    }

    void BindingUi::SetVarInt(PoolString name, int32_t value) {
        CoreManager::GetUIVars().Set(name, value);
    }

    void BindingUi::SetVarFloat(PoolString name, float value) {
        CoreManager::GetUIVars().Set(name, value);
    }

    void BindingUi::SetVolume(PoolString bus, PoolString level) {
        const Optional<AudioLevelId> found = FindAudioLevel(bus.ToStringView());
        if (!found) {
            if (_unknownLevels.insert(bus).second) {
                LOG_WARNING("Bindings '{}': SetVolume: there is no audio level '{}'", _documentName, bus.ToStringView());
            }
            return;
        }
        const Optional<float> position = UIText::ParseFiniteFloat(level.ToStringView());
        if (!position) {
            if (_badValues.insert(level).second) {
                LOG_WARNING("Bindings '{}': SetVolume: '{}' is no number", _documentName, level.ToStringView());
            }
            return;
        }
        SetAudioLevelVolume(CoreManager::GetAudio(), *found, *position);
    }

    void BindingUi::SetMuted(PoolString bus, PoolString muted) {
        const Optional<AudioLevelId> found = FindAudioLevel(bus.ToStringView());
        if (!found) {
            if (_unknownLevels.insert(bus).second) {
                LOG_WARNING("Bindings '{}': SetMuted: there is no audio level '{}'", _documentName, bus.ToStringView());
            }
            return;
        }
        bool value = false;
        if (StrictText::ParseBool(muted.ToStringView(), value) != StrictText::Status::Ok) {
            if (_badValues.insert(muted).second) {
                LOG_WARNING("Bindings '{}': SetMuted: '{}' is neither true nor false", _documentName, muted.ToStringView());
            }
            return;
        }
        SetAudioLevelMuted(CoreManager::GetAudio(), *found, value);
    }

    void BindingUi::SetTheme(PoolString theme) {
        if (CoreManager::GetUIThemes().SetTheme(theme) || !_unknownThemes.insert(theme).second) {
            return;
        }
        LOG_WARNING("Bindings '{}': SetTheme: there is no theme '{}'", _documentName, theme.ToStringView());
    }

    void BindingUi::OpenWindow(PoolString window) {
        CoreManager::GetUIWindows().Open(window);
    }

    void BindingUi::CloseWindow(PoolString window) {
        CoreManager::GetUIWindows().Close(window);
    }

    void BindingUi::QueueWindow(PoolString window, PoolString value) {
        CoreManager::GetUIWindows().Enqueue(window, value);
    }

    void BindingUi::ClearWindows() {
        CoreManager::GetUIWindows().Clear();
    }

    void BindingUi::TakeBack() {
        CoreManager::GetLifecycle().TakeBack();
    }

    void BindingUi::Act(PoolString action, PoolString value) {
        InputEvents::ActionEvent::Emit(action, value);
    }

}  // namespace BECore
