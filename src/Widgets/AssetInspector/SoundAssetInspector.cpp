#include "SoundAssetInspector.h"

#include <BECore/Audio/AudioManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <Widgets/AssetInspector/AssetInspectorText.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/Icons/IconsLucide.h>
#include <imgui.h>

namespace BECore {

    SoundAssetInspector::SoundAssetInspector(const AssetInspectorContext& context) : _path(context.path) {}

    SoundAssetInspector::~SoundAssetInspector() {
        Stop();
    }

    void SoundAssetInspector::OnFileChanged() {
        Stop();
        _clip.Reset();
        _loaded = false;
    }

    const AudioClip* SoundAssetInspector::GetClip() {
        if (!_loaded) {
            _loaded = true;
            _clip = CoreManager::GetResourceManager().Load<AudioClip>(_path.ToStringView());
        }
        return _clip && _clip->GetState() == ResourceState::Loaded ? _clip.Get() : nullptr;
    }

    void SoundAssetInspector::Stop() {
        if (_playing.IsValid()) {
            CoreManager::GetAudio().Stop(_playing);
            _playing = AudioHandle{};
        }
    }

    void SoundAssetInspector::Draw() {
        const AudioClip* const clip = GetClip();
        if (clip == nullptr) {
            DrawAssetWarning("The sound could not be loaded; the log says why");
            return;
        }
        ImGui::Text("Duration: %.2f s", clip->GetDurationSeconds());
        ImGui::Text("Rate: %u Hz", clip->GetFormat().sampleRate);
        ImGui::Text("Channels: %u", clip->GetFormat().channels);
        DrawPlayer(*clip);
    }

    void SoundAssetInspector::DrawPlayer(const AudioClip& clip) {
        AudioManager& audio = CoreManager::GetAudio();
        if (IconTextButton(ICON_LC_PLAY, "Play", "Play the sound from its start, on the Ui bus")) {
            Stop();
            _playing = audio.Play(clip, AudioBus::Ui);
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!_playing.IsValid() || !audio.IsPlaying(_playing));
        if (IconTextButton(ICON_LC_SQUARE, "Stop", "Stop the sound")) {
            Stop();
        }
        ImGui::EndDisabled();
        if (audio.GetSettings().LevelOf(AudioBus::Ui)._muted) {
            DrawAssetWarning("The Ui bus is muted, so nothing is heard");
        }
        if (audio.GetSettings()._master._muted) {
            DrawAssetWarning("The master volume is muted, so nothing is heard");
        }
    }

}  // namespace BECore
