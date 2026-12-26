#include "HeightMapAssetInspector.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Terrain/HeightField.h>
#include <EASTL/algorithm.h>
#include <Widgets/AssetInspector/AssetInspectorHost.h>
#include <Widgets/AssetInspector/AssetInspectorText.h>
#include <Widgets/AssetInspector/TerrainFilesControl.h>
#include <Widgets/EditorLayout/EditorBack.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/EditorLayout/PhoneWindowPlacement.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiFonts.h>
#include <imgui.h>

namespace BECore {

    namespace {

        // Sizes in em, so the view follows the font scale
        constexpr float kPictureHeightEm = 12.0f;
        constexpr float kNumberEm = 6.0f;
        constexpr float kVectorEm = 12.0f;
        constexpr float kComboEm = 8.0f;
        constexpr float kHalf = 0.5f;
        constexpr float kDragSpeed = 0.25f;
        constexpr size_t kPathCapacity = 256;
        constexpr const char* kReplacePopup = "Replace the weight map?###replaceWeightMap";

        /// The drag field of the name @p name, the name behind it in the UI font
        template <typename TDraw>
        void DrawField(const char* name, float widthEm, TDraw draw) {
            ImGui::PushID(name);
            {
                const ScopedMonoFont mono;
                ImGui::SetNextItemWidth(ImGui::GetFontSize() * widthEm);
                draw();
            }
            ImGui::SameLine();
            ImGui::TextUnformatted(name);
            ImGui::PopID();
        }

        void DrawNumber(const char* name, float& value) {
            DrawField(name, kNumberEm, [&value] { ImGui::DragFloat("##value", &value, kDragSpeed, 0.0f, 0.0f, "%.2f"); });
        }

        void DrawPair(const char* name, float& first, float& second) {
            DrawField(name, kVectorEm, [&first, &second] {
                float values[] = {first, second};
                if (ImGui::DragFloat2("##value", values, kDragSpeed, 0.0f, 0.0f, "%.2f")) {
                    first = values[0];
                    second = values[1];
                }
            });
        }

        template <typename TEnum>
        void DrawEnum(const char* name, TEnum& value) {
            DrawField(name, kComboEm, [&value] {
                if (ImGui::BeginCombo("##value", EnumUtils<TEnum>::ToPoolString(value).CStr())) {
                    for (const TEnum other : EnumUtils<TEnum>::Values()) {
                        if (ImGui::Selectable(EnumUtils<TEnum>::ToPoolString(other).CStr(), other == value)) {
                            value = other;
                        }
                    }
                    ImGui::EndCombo();
                }
            });
        }

        void DrawNote(const HeightMapNote& note) {
            if (note.text.empty()) {
                return;
            }
            if (note.isRefusal) {
                DrawAssetWarning(note.text);
            } else {
                ImGui::TextWrapped("%s", note.text.c_str());
            }
        }

        /// The fields of a slope or a height rule
        void DrawBand(TerrainPaintRule& rule) {
            bool isSlope = std::holds_alternative<TerrainSlopeBand>(rule.where);
            DrawField("By", kComboEm, [&rule, &isSlope] {
                if (ImGui::BeginCombo("##value", isSlope ? "slope" : "height")) {
                    if (ImGui::Selectable("slope", isSlope) && !isSlope) {
                        rule.where = TerrainSlopeBand{};
                        isSlope = true;
                    }
                    if (ImGui::Selectable("height", !isSlope) && isSlope) {
                        rule.where = TerrainHeightBand{};
                        isSlope = false;
                    }
                    ImGui::EndCombo();
                }
            });
            DrawField("Layer", kNumberEm, [&rule] {
                const uint32_t first = 0;
                const uint32_t last = kTerrainLayers - 1;
                ImGui::SliderScalar("##value", ImGuiDataType_U32, &rule.layer, &first, &last);
            });
            if (TerrainSlopeBand* const slope = std::get_if<TerrainSlopeBand>(&rule.where)) {
                DrawPair("From, to (degrees)", slope->from, slope->to);
            } else if (TerrainHeightBand* const height = std::get_if<TerrainHeightBand>(&rule.where)) {
                DrawPair("From, to (m)", height->from, height->to);
            }
        }

    }  // namespace

    HeightMapAssetInspector::HeightMapAssetInspector(const AssetInspectorContext& context) : _host(context.host), _model(context.path, context.fileSystem, context.host.GetTerrainEdits()) {
        Subscribe<RenderEvents::DeviceResetEvent, &HeightMapAssetInspector::OnDeviceReset>(this);
    }

    HeightMapAssetInspector::~HeightMapAssetInspector() {
        ReleasePicture();
    }

    void HeightMapAssetInspector::OnFileChanged() {
        _model.Read();
    }

    bool HeightMapAssetInspector::TakeFileWritten() {
        return eastl::exchange(_wrote, false);
    }

    void HeightMapAssetInspector::OnDeviceReset(const RenderEvents::DeviceResetEvent& event) {
        // A texture made from pixels is one the renderer cannot make again; a reset of the render targets alone leaves it
        if (!event.targetsOnly) {
            ReleasePicture();
        }
    }

    void HeightMapAssetInspector::ReleasePicture() {
        if (_picture) {
            // A backend may free the image at once, while a frame in flight still samples it
            const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer();
            if (renderer && renderer->GetId() == _rendererId) {
                renderer->WaitIdle();
            }
            _picture.Reset();
        }
        _pictureRevision = 0;
    }

    void HeightMapAssetInspector::DrawPicture() {
        const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer();
        if (!renderer || _model.GetPictureSide() == 0) {
            return;
        }
        if (_pictureRevision != _model.GetRevision() || renderer->GetId() != _rendererId) {
            ReleasePicture();
            _rendererId = renderer->GetId();
            _pictureRevision = _model.GetRevision();
            _picture = renderer->CreateTexture(_model.GetPicture().data(), _model.GetPictureSide(), _model.GetPictureSide(), TextureMips::None());
        }
        if (!_picture) {
            return;
        }
        const float width = ImGui::GetContentRegionAvail().x;
        const float side = eastl::min(width, ImGui::GetFontSize() * kPictureHeightEm);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (width - side) * kHalf);
        ImGui::Image(static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(_picture->GetNativeHandle())), ImVec2(side, side));
    }

    void HeightMapAssetInspector::Draw() {
        if (!_model.GetProblem().empty()) {
            DrawAssetWarning(_model.GetProblem());
            return;
        }
        ImGui::Text("Samples: %u x %u", _model.GetSide(), _model.GetSide());
        ImGui::Text("Raw values: %u to %u of %.0f", _model.GetLowestRaw(), _model.GetHighestRaw(), kMaxRawHeightSample);
        DrawPicture();
        DrawTile();
        DrawOperation();
        DrawPaint();
    }

    void HeightMapAssetInspector::DrawTile() {
        HeightMapInputs& inputs = _model.GetInputs();
        ImGui::SeparatorText("Tile");
        ImGui::TextDisabled("%s", _model.IsTileOfScene() ? "As the tile of the active scene that names this file" : "No tile of the active scene names this file: a new tile's values");
        DrawPair("Size (m)", inputs.tile.size.x, inputs.tile.size.y);
        DrawNumber("Lowest (m)", inputs.tile.minHeight);
        DrawNumber("Highest (m)", inputs.tile.maxHeight);
    }

    void HeightMapAssetInspector::DrawOperation() {
        HeightMapInputs& inputs = _model.GetInputs();
        ImGui::SeparatorText("Reshape");
        DrawEnum("Operation", inputs.operation);
        ImGui::PushID("operation");
        switch (inputs.operation) {
            case HeightMapOperation::Level:
                DrawNumber("Height (m)", inputs.level.height);
                break;
            case HeightMapOperation::Noise:
                DrawNumber("Amplitude (m)", inputs.noise.amplitude);
                DrawNumber("Wavelength (m)", inputs.noise.wavelength);
                DrawField("Seed", kNumberEm, [&inputs] { ImGui::DragScalar("##value", ImGuiDataType_U32, &inputs.noise.seed); });
                DrawPair("Offset x, z (m)", inputs.noise.offsetX, inputs.noise.offsetZ);
                break;
            case HeightMapOperation::Hill:
                DrawPair("Centre x, z (m)", inputs.hill.x, inputs.hill.z);
                DrawNumber("Radius (m)", inputs.hill.radius);
                DrawNumber("Height (m)", inputs.hill.height);
                break;
            case HeightMapOperation::Flat:
                DrawPair("Centre x, z (m)", inputs.flat.x, inputs.flat.z);
                DrawNumber("Radius (m)", inputs.flat.radius);
                DrawNumber("Blend (m)", inputs.flat.blend);
                DrawNumber("Height (m)", inputs.flat.height);
                break;
            case HeightMapOperation::Road:
                DrawNumber("Width (m)", inputs.road.width);
                DrawNumber("Depth (m)", inputs.road.depth);
                DrawNumber("Shoulder (m)", inputs.road.shoulder);
                DrawRoadPoints();
                break;
        }
        ImGui::PopID();
        if (IconTextButton(ICON_LC_CHECK, "Apply", "Write the operation into the file now")) {
            _wrote = _model.Apply() || _wrote;
        }
        ImGui::SameLine();
        if (IconTextButton(ICON_LC_UNDO_2, "Undo", "Take back the last operation on this file")) {
            _wrote = _model.Undo() || _wrote;
        }
        DrawNote(_model.GetShapeNote());
    }

    void HeightMapAssetInspector::DrawRoadPoints() {
        Vector<Vec3>& points = _model.GetInputs().road.points;
        Optional<size_t> removed;
        for (size_t i = 0; i < points.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            Vec3& point = points[i];
            {
                const ScopedMonoFont mono;
                ImGui::SetNextItemWidth(ImGui::GetFontSize() * kVectorEm);
                float values[] = {point.x, point.y, point.z};
                if (ImGui::DragFloat3("##point", values, kDragSpeed, 0.0f, 0.0f, "%.2f")) {
                    point = Vec3{values[0], values[1], values[2]};
                }
            }
            ImGui::SameLine();
            if (IconButton(ICON_LC_X, "Remove the point", "removePoint")) {
                removed = i;
            }
            ImGui::PopID();
        }
        if (removed) {
            points.erase(points.begin() + *removed);
        }
        ImGui::BeginDisabled(points.size() >= kMaxTerrainRequestRoadPoints);
        if (IconTextButton(ICON_LC_PLUS, "Add point", "Another point of the line: x, height, z")) {
            points.push_back(points.empty() ? Vec3{} : points.back());
        }
        ImGui::EndDisabled();
    }

    void HeightMapAssetInspector::DrawPaint() {
        HeightMapInputs& inputs = _model.GetInputs();
        ImGui::SeparatorText("Paint layers");
        DrawField("Weight map", kVectorEm, [&inputs] {
            // ImGui keeps the text of the field while it is edited, so the buffer is filled anew in each frame
            char text[kPathCapacity];
            snprintf(text, sizeof(text), "%s", inputs.weightMap.c_str());
            if (ImGui::InputText("##value", text, sizeof(text))) {
                inputs.weightMap = text;
            }
        });
        DrawField("Pixels a side", kNumberEm, [&inputs] {
            char side[16];
            snprintf(side, sizeof(side), "%u", inputs.weightMapSide);
            if (ImGui::BeginCombo("##value", side)) {
                for (uint32_t other = kMinWeightMapSide; other <= kMaxWeightMapSide; other *= 2) {
                    snprintf(side, sizeof(side), "%u", other);
                    if (ImGui::Selectable(side, other == inputs.weightMapSide)) {
                        inputs.weightMapSide = other;
                    }
                }
                ImGui::EndCombo();
            }
        });
        DrawRules();
        if (IconTextButton(ICON_LC_PAINTBRUSH, "Paint", "Write the weight map of these rules; layer 0 is what no rule covers")) {
            Paint(false);
        }
        DrawNote(_model.GetPaintNote());
        DrawReplaceQuestion();
    }

    void HeightMapAssetInspector::DrawRules() {
        Vector<TerrainPaintRule>& rules = _model.GetInputs().rules;
        Optional<size_t> removed;
        for (size_t i = 0; i < rules.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            ImGui::Text("Rule %zu", i + 1);
            ImGui::SameLine();
            if (IconButton(ICON_LC_X, "Remove the rule", "removeRule")) {
                removed = i;
            }
            DrawBand(rules[i]);
            ImGui::PopID();
        }
        if (removed) {
            rules.erase(rules.begin() + *removed);
        }
        ImGui::BeginDisabled(rules.size() >= kMaxTerrainRequestShapes);
        if (IconTextButton(ICON_LC_PLUS, "Add rule", "A later rule paints over the earlier ones")) {
            TerrainPaintRule& added = rules.emplace_back();
            added.layer = 1;
            added.where = TerrainSlopeBand{};
        }
        ImGui::EndDisabled();
    }

    void HeightMapAssetInspector::Paint(bool replace) {
        const auto evict = [this](StringView written) { _host.Evict(written); };
        const HeightMapPaint done = _model.Paint(replace, evict);
        _askReplace = done == HeightMapPaint::Exists;
        if (done == HeightMapPaint::Painted) {
            _host.AssetFilesChanged();
        }
    }

    void HeightMapAssetInspector::DrawReplaceQuestion() {
        if (_askReplace) {
            ImGui::OpenPopup(kReplacePopup);
            _askReplace = false;
        }
        ConstrainNextPopup();
        if (!ImGui::BeginPopupModal(kReplacePopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            return;
        }
        ImGui::Text("'%s' is there already. Paint over it?", _model.GetInputs().weightMap.c_str());
        ImGui::Separator();
        const bool replace = IconTextButton(ICON_LC_PAINTBRUSH, "Paint over");
        ImGui::SameLine();
        const bool cancel = IconTextButton(ICON_LC_X, "Cancel") || TakeBackDismiss() || (ImGui::IsWindowFocused() && ImGui::IsKeyPressed(ImGuiKey_Escape, false));
        if (replace || cancel) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
        if (replace) {
            Paint(true);
        }
    }

}  // namespace BECore
