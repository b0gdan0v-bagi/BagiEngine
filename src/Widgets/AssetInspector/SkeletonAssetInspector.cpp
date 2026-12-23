#include "SkeletonAssetInspector.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <EASTL/algorithm.h>
#include <Widgets/AssetInspector/AssetInspectorText.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/TextureEditor/SpriteLibraryView.h>
#include <cfloat>
#include <cstdio>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr float kWarningsHeightLines = 5.0f;
        constexpr float kClipsHeightLines = 7.0f;
        constexpr float kSkinsHeightLines = 5.0f;
        constexpr float kEventsHeightLines = 4.0f;
        /// The picture keeps this much height in a window whose rest leaves it less
        constexpr float kPictureHeightEm = 18.0f;
        constexpr float kHalf = 0.5f;
        /// A name of a file may be of any length; this much of it is in a label
        constexpr size_t kNameInLabel = 96;
        constexpr size_t kLabelCapacity = kNameInLabel + 32;

        /// @p name cut to what a label holds
        int NameLength(StringView name) {
            return static_cast<int>(eastl::min(name.size(), kNameInLabel));
        }

    }  // namespace

    SkeletonAssetInspector::SkeletonAssetInspector(const AssetInspectorContext& context) : _preview(context.path) {}

    void SkeletonAssetInspector::OnFileChanged() {
        _preview.Reload();
    }

    void SkeletonAssetInspector::Draw() {
        const SkeletonData* const data = _preview.GetData();
        if (data == nullptr) {
            DrawAssetWarning(SkeletonPreview::kNotLoaded);
            return;
        }
        // Not game time, which stands still while the editor edits
        _preview.Advance(ImGui::GetIO().DeltaTime);
        // First: it binds the sprites, which the warnings below tell about
        IRenderer* const renderer = CoreManager::GetRenderer().Get();
        const IRenderTarget* const target = renderer != nullptr ? _preview.Render(*renderer) : nullptr;
        if (renderer == nullptr) {
            _preview.ReleaseTarget();
        }
        DrawSummary(*data, _preview.GetClip());
        DrawWarnings();
        DrawClips(*data);
        DrawPlayback(*data);
        DrawSkins(*data);
        DrawEvents();
        DrawPicture(target);
    }

    void SkeletonAssetInspector::DrawSummary(const SkeletonData& data, Optional<uint32_t> clip) {
        ImGui::Text("Bones: %zu   Slots: %zu   Skins: %zu   Clips: %zu", data.bones.size(), data.slots.size(), data.skins.size(), data.clips.size());
        if (clip) {
            ImGui::Text("Events of the clip: %zu", data.clips[*clip].events.size());
        }
    }

    void SkeletonAssetInspector::DrawWarnings() {
        if (_preview.GetResolvedCount() >= _preview.GetSpriteCount()) {
            return;
        }
        if (BeginAssetList("##warnings", kWarningsHeightLines)) {
            for (uint32_t i = 0; i < _preview.GetSpriteCount(); ++i) {
                if (!_preview.IsSpriteResolved(i)) {
                    // Formatted by ImGui: the line is drawn every frame
                    ImGui::PushStyleColor(ImGuiCol_Text, GetImGuiPalette().warning);
                    ImGui::TextWrapped("The Sprite Library has no picture for the sprite '%s'; what shows it is not drawn", _preview.GetSpriteName(i).CStr());
                    ImGui::PopStyleColor();
                }
            }
        }
        ImGui::EndChild();
    }

    void SkeletonAssetInspector::DrawClips(const SkeletonData& data) {
        ImGui::SeparatorText("Animation");
        if (BeginAssetList("##clips", kClipsHeightLines)) {
            const Optional<uint32_t> selected = _preview.GetClip();
            if (ImGui::Selectable("Setup pose", !selected)) {
                _preview.SelectClip(std::nullopt);
            }
            for (uint32_t i = 0; i < data.clips.size(); ++i) {
                const SkeletonClip& clip = data.clips[i];
                const StringView name = clip.name.ToStringView();
                char label[kLabelCapacity];
                snprintf(label, sizeof(label), "%.*s (%.2f s)###clip", NameLength(name), name.data(), clip.duration);
                // Two clips may share a name
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::Selectable(label, selected == i)) {
                    _preview.SelectClip(i);
                }
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
    }

    void SkeletonAssetInspector::DrawPlayback(const SkeletonData& data) {
        const Optional<uint32_t> clip = _preview.GetClip();
        const bool playing = _preview.IsPlaying() && clip;
        ImGui::BeginDisabled(!clip);
        if (IconTextButton(playing ? ICON_LC_PAUSE : ICON_LC_PLAY, playing ? "Pause###play" : "Play###play", playing ? "Hold the pose" : "Play the clip in a loop")) {
            _preview.SetPlaying(!playing);
        }
        ImGui::SameLine();
        float time = _preview.GetTime();
        ImGui::SetNextItemWidth(-FLT_MIN);
        const ScopedMonoFont mono;
        if (ImGui::SliderFloat("##time", &time, 0.0f, clip ? data.clips[*clip].duration : 0.0f, "%.2f s", ImGuiSliderFlags_AlwaysClamp)) {
            _preview.Seek(time);
        }
        ImGui::EndDisabled();
    }

    void SkeletonAssetInspector::DrawSkins(const SkeletonData& data) {
        if (data.skins.size() < 2) {
            return;
        }
        ImGui::SeparatorText("Skins");
        if (BeginAssetList("##skins", kSkinsHeightLines)) {
            for (uint32_t i = 0; i < data.skins.size(); ++i) {
                const StringView name = data.skins[i].name.ToStringView();
                char label[kLabelCapacity];
                snprintf(label, sizeof(label), "%.*s###skin", NameLength(name), name.data());
                bool on = _preview.IsSkinOn(i);
                // The default skin is the fallback of every other
                ImGui::BeginDisabled(i == 0);
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::Checkbox(label, &on)) {
                    _preview.SetSkinOn(i, on);
                }
                ImGui::PopID();
                ImGui::EndDisabled();
            }
        }
        ImGui::EndChild();
    }

    void SkeletonAssetInspector::DrawEvents() {
        if (_preview.GetPassedCount() == 0) {
            return;
        }
        ImGui::SeparatorText("Events passed");
        if (BeginAssetList("##events", kEventsHeightLines)) {
            for (size_t i = 0; i < _preview.GetPassedCount(); ++i) {
                const SkeletonPreview::PassedEvent& event = _preview.GetPassed(i);
                const StringView name = event.name.ToStringView();
                const StringView clip = event.clip.ToStringView();
                ImGui::Text("%.*s  (%.*s)", NameLength(name), name.data(), NameLength(clip), clip.data());
            }
        }
        ImGui::EndChild();
    }

    void SkeletonAssetInspector::DrawPicture(const IRenderTarget* target) {
        if (target == nullptr) {
            DrawAssetWarning(_preview.GetProblem().empty() ? StringView("The picture needs a renderer") : _preview.GetProblem());
            return;
        }
        const float width = ImGui::GetContentRegionAvail().x;
        const float height = eastl::max(ImGui::GetContentRegionAvail().y, ImGui::GetFontSize() * kPictureHeightEm);
        const FitSize fit = FitInside(static_cast<float>(target->GetWidth()), static_cast<float>(target->GetHeight()), width, height, false);
        if (fit.w <= 0.0f || fit.h <= 0.0f) {
            return;
        }
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (width - fit.w) * kHalf);
        const ImVec2 corner = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(fit.w, fit.h));
        ImGui::GetWindowDrawList()->AddImage(static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(target->GetImGuiTextureId())), corner, ImVec2(corner.x + fit.w, corner.y + fit.h));
    }

}  // namespace BECore
