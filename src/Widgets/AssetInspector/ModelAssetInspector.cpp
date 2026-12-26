#include "ModelAssetInspector.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <EASTL/algorithm.h>
#include <Widgets/AssetBrowser/AssetFileOps.h>
#include <Widgets/AssetBrowser/AssetModelLods.h>
#include <Widgets/AssetInspector/AssetInspectorText.h>
#include <Widgets/AssetInspector/PreviewPicture.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiFonts.h>
#include <cfloat>
#include <cstdio>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr float kWarningsHeightLines = 5.0f;
        constexpr float kClipsHeightLines = 7.0f;
        /// The picture keeps this much height in a window whose rest leaves it less
        constexpr float kPictureHeightEm = 18.0f;
        constexpr float kLevelCountWidthEm = 8.0f;
        /// One level is the model alone, which "Remove levels" asks for
        constexpr int kMinLevelsToMake = 2;

    }  // namespace

    ModelAssetInspector::ModelAssetInspector(const AssetInspectorContext& context) : _preview(context.path), _fileSystem(context.fileSystem), _path(context.path) {
        ReadOwnership();
    }

    void ModelAssetInspector::OnFileChanged() {
        _preview.Reload();
        _levels.clear();
        _lodRefusal.clear();
        ReadOwnership();
    }

    bool ModelAssetInspector::TakeFileWritten() {
        return eastl::exchange(_isFileWritten, false);
    }

    void ModelAssetInspector::ReadOwnership() {
        const auto own = CheckAssetChange(_fileSystem, _path.ToStringView());
        _locked = own ? String() : own.error();
    }

    void ModelAssetInspector::MakeLevels(uint32_t levels, bool replace) {
        ModelLodSettings settings;
        settings.levels = levels;
        settings.replace = replace;
        auto made = MakeAssetModelLods(_fileSystem, _path.ToStringView(), settings);
        _lodRefusal.clear();
        _lodWarnings.clear();
        if (!made) {
            _lodRefusal = std::move(made.error().message);
            return;
        }
        _lodWarnings = std::move(made->warnings);
        _isFileWritten = true;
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
        DrawLevels(*data);
        DrawClips(*data);
        DrawPlayback(*data);
        DrawPicture();
    }

    void ModelAssetInspector::DrawSummary(const ModelData& data) {
        size_t joints = 0;
        for (const ModelSkin& skin : data.skins) {
            joints += skin.joints.size();
        }
        ImGui::TextWrapped("Meshes: %zu   Joints: %zu   Images: %zu   Clips: %zu", data.meshes.size(), joints, data.images.size(), data.clips.size());
    }

    void ModelAssetInspector::DrawWarnings(const ModelData& data) {
        if (data.warnings.empty()) {
            return;
        }
        if (BeginAssetList("##warnings", kWarningsHeightLines)) {
            for (const String& warning : data.warnings) {
                DrawAssetWarning(warning);
            }
        }
        ImGui::EndChild();
    }

    void ModelAssetInspector::DrawLevels(const ModelData& data) {
        if (_levels.empty()) {
            _levels = CountModelLevels(data);
            _hasForeignLods = HasAssetModelLodsMadeElsewhere(_fileSystem, _path.ToStringView());
        }
        ImGui::SeparatorText("Levels of detail");
        for (size_t i = 0; i < _levels.size(); ++i) {
            const ModelLevel& level = _levels[i];
            if (level.screenSize > 0.0f) {
                ImGui::Text("Level %zu: %zu triangles, down to %.3g of the picture's height", i, level.triangles, level.screenSize);
            } else {
                ImGui::Text("Level %zu: %zu triangles", i, level.triangles);
            }
        }

        const bool isOwn = _locked.empty();
        ImGui::BeginDisabled(!isOwn);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * kLevelCountWidthEm);
        ImGui::SliderInt("##levelCount", &_levelCount, kMinLevelsToMake, static_cast<int>(kMaxModelLodLevels), "%d levels", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SameLine();
        if (IconTextButton(ICON_LC_LAYERS, "Make levels of detail###makeLods", isOwn ? "Write coarser copies of the meshes into the file, the model itself counted as one level" : _locked.c_str())) {
            MakeLevels(static_cast<uint32_t>(_levelCount));
        }
        ImGui::BeginDisabled(_levels.size() == 1);
        if (IconTextButton(ICON_LC_TRASH_2, "Remove levels###removeLods", isOwn ? "Take the levels made here out of the file" : _locked.c_str())) {
            MakeLevels(1);
        }
        ImGui::EndDisabled();
        if (_hasForeignLods &&
            IconTextButton(ICON_LC_REPLACE, "Replace levels made elsewhere###replaceLods", "Take out the levels the file came with and write the engine's own, as many as the slider says")) {
            MakeLevels(static_cast<uint32_t>(_levelCount), true);
        }
        ImGui::EndDisabled();

        if (!_lodRefusal.empty()) {
            DrawAssetWarning(_lodRefusal);
        }
        for (const String& warning : _lodWarnings) {
            DrawAssetWarning(warning);
        }
    }

    void ModelAssetInspector::DrawClips(const ModelData& data) {
        SectionTitle("Animation");
        if (BeginAssetList("##clips", kClipsHeightLines)) {
            const Optional<uint32_t> selected = _preview.GetClip();
            if (ImGui::Selectable("Rest pose", !selected)) {
                _preview.SelectClip(std::nullopt);
            }
            for (uint32_t i = 0; i < data.clips.size(); ++i) {
                const ModelClip& clip = data.clips[i];
                const StringView name = clip.name.ToStringView();
                char label[kAssetLabelCapacity];
                snprintf(label, sizeof(label), "%.*s (%.2f s)###clip", AssetNameLength(name), name.data(), clip.duration);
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
        const float height = eastl::max(ImGui::GetContentRegionAvail().y, ImGui::GetFontSize() * kPictureHeightEm);
        const Vec2 turn = DrawPreviewPicture(*target, height);
        _preview.Turn(turn.x, turn.y);
    }

}  // namespace BECore
