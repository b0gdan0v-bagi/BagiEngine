#include "ModelAssetInspector.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <EASTL/algorithm.h>
#include <Widgets/AssetInspector/AssetInspectorText.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/TextureEditor/SpriteLibraryView.h>
#include <cfloat>
#include <cstdio>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr float kWarningsHeightLines = 5.0f;
        constexpr float kClipsHeightLines = 7.0f;
        /// The picture keeps this much height in a window whose rest leaves it less
        constexpr float kPictureHeightEm = 18.0f;
        constexpr float kHalf = 0.5f;
        constexpr float kRadiansPerPixel = 0.01f;
        /// A name of a file may be of any length; this much of it is a clip's label
        constexpr size_t kClipNameInLabel = 96;
        constexpr size_t kClipLabelCapacity = kClipNameInLabel + 32;

        /// A list as high as its rows, scrolling past @p lines of text; end it with `ImGui::EndChild`
        bool BeginList(const char* id, float lines) {
            ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, ImGui::GetTextLineHeightWithSpacing() * lines));
            return ImGui::BeginChild(id, ImVec2(0.0f, 0.0f), ImGuiChildFlags_AutoResizeY);
        }

    }  // namespace

    ModelAssetInspector::ModelAssetInspector(const AssetInspectorContext& context) : _preview(context.path) {}

    void ModelAssetInspector::OnFileChanged() {
        _preview.Reload();
    }

    void ModelAssetInspector::Draw() {
        const ModelData* const data = _preview.GetData();
        if (data == nullptr) {
            DrawAssetWarning(ModelPreview::kNotLoaded);
            return;
        }
        // Not game time, which stands still while the editor edits
        _preview.Advance(ImGui::GetIO().DeltaTime);
        DrawSummary(*data);
        DrawWarnings(*data);
        DrawClips(*data);
        DrawPlayback(*data);
        DrawPicture();
    }

    void ModelAssetInspector::DrawSummary(const ModelData& data) {
        size_t joints = 0;
        for (const ModelSkin& skin : data.skins) {
            joints += skin.joints.size();
        }
        ImGui::Text("Meshes: %zu   Joints: %zu   Images: %zu   Clips: %zu", data.meshes.size(), joints, data.images.size(), data.clips.size());
    }

    void ModelAssetInspector::DrawWarnings(const ModelData& data) {
        if (data.warnings.empty()) {
            return;
        }
        if (BeginList("##warnings", kWarningsHeightLines)) {
            for (const String& warning : data.warnings) {
                DrawAssetWarning(warning);
            }
        }
        ImGui::EndChild();
    }

    void ModelAssetInspector::DrawClips(const ModelData& data) {
        ImGui::SeparatorText("Animation");
        if (BeginList("##clips", kClipsHeightLines)) {
            const Optional<uint32_t> selected = _preview.GetClip();
            if (ImGui::Selectable("Rest pose", !selected)) {
                _preview.SelectClip(std::nullopt);
            }
            for (uint32_t i = 0; i < data.clips.size(); ++i) {
                const ModelClip& clip = data.clips[i];
                const StringView name = clip.name.ToStringView();
                char label[kClipLabelCapacity];
                snprintf(label, sizeof(label), "%.*s (%.2f s)###clip", static_cast<int>(eastl::min(name.size(), kClipNameInLabel)), name.data(), clip.duration);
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

    void ModelAssetInspector::DrawPlayback(const ModelData& data) {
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

    void ModelAssetInspector::DrawPicture() {
        IRenderer* const renderer = CoreManager::GetRenderer().Get();
        if (renderer == nullptr) {
            _preview.ReleaseTarget();
            return;
        }
        const IRenderTarget* const target = _preview.Render(*renderer);
        if (target == nullptr) {
            DrawAssetWarning(_preview.GetProblem());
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
        // An item with an id, so a drag on the picture turns the model and never moves the window
        ImGui::InvisibleButton("##view", ImVec2(fit.w, fit.h));
        // Not in the frame of the press: its delta is the way the pointer came here, a whole jump for a touch
        if (ImGui::IsItemActive() && !ImGui::IsItemActivated()) {
            // The side under the pointer follows it
            const ImVec2 delta = ImGui::GetIO().MouseDelta;
            _preview.Turn(-delta.x * kRadiansPerPixel, delta.y * kRadiansPerPixel);
        }
        ImGui::GetWindowDrawList()->AddImage(static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(target->GetImGuiTextureId())), corner, ImVec2(corner.x + fit.w, corner.y + fit.h));
    }

}  // namespace BECore
