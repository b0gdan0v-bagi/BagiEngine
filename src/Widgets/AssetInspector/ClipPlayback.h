#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/AssetInspector/AssetInspectorText.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiFonts.h>
#include <cfloat>
#include <cstdint>
#include <cstdio>
#include <imgui.h>

namespace BECore {

    inline constexpr float kClipsHeightLines = 7.0f;

    /// The clips of a preview to choose from, under @p restLabel for no clip. Inside a window
    template <typename TPreview, typename TClips>
    void DrawClipList(TPreview& preview, const TClips& clips, const char* restLabel) {
        SectionTitle("Animation");
        if (BeginAssetList("##clips", kClipsHeightLines)) {
            const Optional<uint32_t> selected = preview.GetClip();
            if (ImGui::Selectable(restLabel, !selected)) {
                preview.SelectClip(std::nullopt);
            }
            for (uint32_t i = 0; i < clips.size(); ++i) {
                const auto& clip = clips[i];
                const StringView name = clip.name.ToStringView();
                char label[kAssetLabelCapacity];
                snprintf(label, sizeof(label), "%.*s (%.2f s)###clip", AssetNameLength(name), name.data(), clip.duration);
                // Two clips may share a name
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::Selectable(label, selected == i)) {
                    preview.SelectClip(i);
                }
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
    }

    /// Play or pause and the time of the chosen clip, disabled without one. Inside a window
    template <typename TPreview, typename TClips>
    void DrawClipPlayback(TPreview& preview, const TClips& clips) {
        const Optional<uint32_t> clip = preview.GetClip();
        const bool playing = preview.IsPlaying() && clip;
        ImGui::BeginDisabled(!clip);
        if (IconTextButton(playing ? ICON_LC_PAUSE : ICON_LC_PLAY, playing ? "Pause###play" : "Play###play", playing ? "Hold the pose" : "Play the clip in a loop")) {
            preview.SetPlaying(!playing);
        }
        ImGui::SameLine();
        float time = preview.GetTime();
        ImGui::SetNextItemWidth(-FLT_MIN);
        const ScopedMonoFont mono;
        if (ImGui::SliderFloat("##time", &time, 0.0f, clip ? clips[*clip].duration : 0.0f, "%.2f s", ImGuiSliderFlags_AlwaysClamp)) {
            preview.Seek(time);
        }
        ImGui::EndDisabled();
    }

}  // namespace BECore
