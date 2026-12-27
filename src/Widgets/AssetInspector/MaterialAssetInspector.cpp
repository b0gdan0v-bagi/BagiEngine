#include "MaterialAssetInspector.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/BlendMode.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Material/MaterialDocument.h>
#include <BECore/Renderer/Material/MaterialEdits.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <EASTL/algorithm.h>
#include <Widgets/AssetInspector/AssetInspectorText.h>
#include <Widgets/AssetInspector/MaterialPreview.h>
#include <Widgets/AssetInspector/PreviewPicture.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/FieldDrawers/AssetPicker.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiFonts.h>
#include <cstdio>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        constexpr const char* kLitSurface = "(lit surface)";
        struct Ids {
            /// The texture of a sprite shader that the engine binds to what is drawn (Sprite2D.slangh), so a material picks nothing for it
            static constexpr auto drawnTexture = "sprite"_intern;
        };

        constexpr float kValueRange = 1.0f;  // of a slider of a per-sprite value; a typed one may leave it
        constexpr float kDragSpeed = 0.01f;
        constexpr size_t kIdSize = 128;
        /// The picture is this high in a tall window; in a short one it gives the height up to the values, down to the smallest
        constexpr float kPictureHeightEm = 14.0f;
        constexpr float kSmallestPictureHeightEm = 7.0f;
        /// The values keep this much height in a window whose rest leaves them less
        constexpr float kValuesHeightEm = 6.0f;
        constexpr float kSeparatorPixels = 1.0f;  // the height ImGui::Separator() takes

        /// `<name>_<what>`, the id of a button of the row @p name
        struct RowId {
            char text[kIdSize];

            RowId(PoolString name, const char* what) {
                snprintf(text, sizeof(text), "%s_%s", name.CStr(), what);
            }
        };

        /// A combo of the values of the enum, answering the one clicked in it
        template <typename TEnum>
        Optional<TEnum> DrawEnumCombo(const char* label, TEnum value) {
            Optional<TEnum> picked;
            if (ImGui::BeginCombo(label, EnumUtils<TEnum>::ToPoolString(value).CStr())) {
                for (const TEnum other : EnumUtils<TEnum>::Values()) {
                    if (ImGui::Selectable(EnumUtils<TEnum>::ToPoolString(other).CStr(), other == value)) {
                        picked = other;
                    }
                }
                ImGui::EndCombo();
            }
            return picked;
        }

        /// Of the active scene, or the defaults while there is none with 3D
        Lights3D FindSceneLights() {
            const SceneManager* const manager = CoreManager::FindSceneManager();
            const Scene* const scene = manager != nullptr ? manager->GetActiveScene() : nullptr;
            const SceneSpatialSystem* const system = scene != nullptr ? scene->FindSystem<SceneSpatialSystem>() : nullptr;
            return system != nullptr ? system->FindLights() : Lights3D{};
        }

        /// A picker of the file a preview shows and the value picked; answers a new pick
        Optional<PoolString> DrawPreviewFile(const char* id, AssetKind kind, const char* label, PoolString current) {
            const float width = ImGui::CalcItemWidth();
            const Optional<PoolString> picked = DrawAssetPicker(id, kind, current.ToStringView());
            ContinueFieldAfterPicker(width);
            DrawPickedValue(label, current.ToStringView());
            return picked;
        }

    }  // namespace

    MaterialAssetInspector::MaterialAssetInspector(const AssetInspectorContext& context) : XmlDocumentAssetInspector(context, EditorDocumentKind::Material) {}

    MaterialAssetInspector::~MaterialAssetInspector() {
        DropGesture();
    }

    MaterialDocument* MaterialAssetInspector::GetDocument() const {
        return static_cast<MaterialDocument*>(GetFile());
    }

    void MaterialAssetInspector::Draw() {
        if (!BeginDocument()) {
            return;
        }
        if (_view.Sync(*GetDocument()) && _held) {
            // Another writer wrote or a shader was replaced while an item was held: the document wins, and the drag ends here
            // Not DropGesture(), which would make the view just made stale
            _held.reset();
            GetDocument()->Preview(GetDocument()->GetAsset());
            ImGui::ClearActiveID();
        }
        _heldBeforeWidgets = ImGui::GetActiveID();
        ImGui::PushID("materialAsset");
        const bool save = DrawToolbar("Write the unsaved changes to the material file");
        DrawPreview();
        ImGui::Separator();
        DrawValues();
        ImGui::PopID();
        // After the widgets: a gesture that ends in the frame of the click is written first
        FinishGesture();
        if (save) {
            Save();
        }
    }

    void MaterialAssetInspector::OnHidden() {
        if (_held && IsHeldByMouse(_heldItem)) {
            DropGesture();
        } else {
            WriteHeld();
        }
        XmlDocumentAssetInspector::OnHidden();
    }

    void MaterialAssetInspector::DrawPreview() {
        if (!_preview) {
            _preview = MakeUnique<MaterialPreview>(GetPath());
        }
        if (_preview->IsSpriteMaterial()) {
            DrawSpriteControls();
        } else {
            DrawShapeControls();
        }
        // Drawn after the pickers: a swap of the model has to come ahead of this frame's draw of it
        IRenderer* const renderer = CoreManager::GetRenderer().Get();
        if (renderer == nullptr) {
            _preview->ReleaseTarget();
            return;
        }
        const IRenderTarget* const target = _preview->Render(*renderer, FindSceneLights());
        if (target == nullptr) {
            DrawAssetWarning(_preview->GetProblem());
            return;
        }
        if (!_preview->GetNote().empty()) {
            DrawAssetWarning(_preview->GetNote());
        }
        const float em = ImGui::GetFontSize();
        const float below = em * kValuesHeightEm + kSeparatorPixels + ImGui::GetStyle().ItemSpacing.y * 2.0f;
        const float height = eastl::clamp(ImGui::GetContentRegionAvail().y - below, em * kSmallestPictureHeightEm, em * kPictureHeightEm);
        const Vec2 turn = DrawPreviewPicture(*target, height);
        _preview->Turn(turn.x, turn.y);
    }

    void MaterialAssetInspector::DrawShapeControls() {
        if (const Optional<MaterialPreviewShape> shape = DrawEnumCombo("Shape", _preview->GetShape())) {
            _preview->SetShape(*shape);
        }
        if (_preview->GetShape() == MaterialPreviewShape::Model) {
            if (const Optional<PoolString> picked = DrawPreviewFile("previewModel", AssetKind::Model, "Model", _preview->GetModelPath())) {
                _preview->SetModelPath(*picked);
            }
        }
    }

    void MaterialAssetInspector::DrawSpriteControls() {
        if (const Optional<PoolString> picked = DrawPreviewFile("previewPicture", AssetKind::Texture, "Picture", _preview->GetPicturePath())) {
            _preview->SetPicturePath(*picked);
        }
        const Vec4& shown = _preview->GetValues();
        Array<float, 4> values = {shown.x, shown.y, shown.z, shown.w};
        if (ImGui::SliderFloat4("Values", values.data(), -kValueRange, kValueRange)) {
            _preview->SetValues({values[0], values[1], values[2], values[3]});
        }
        ImGui::SetItemTooltip("x y z w of one sprite, tried here and not written to the file");
    }

    void MaterialAssetInspector::DrawValues() {
        const float height = eastl::max(ImGui::GetContentRegionAvail().y, ImGui::GetFontSize() * kValuesHeightEm);
        ImGui::BeginChild("##values", ImVec2(0.0f, height));
        // A file that no longer reads takes no edit
        ImGui::BeginDisabled(!TakesSteps());
        DrawState();
        DrawParameters();
        DrawTextures();
        DrawUnknown();
        ImGui::EndDisabled();
        ImGui::EndChild();
    }

    void MaterialAssetInspector::DrawState() {
        const MaterialAsset& asset = _view.GetAsset();
        if (ImGui::BeginCombo("Shader", asset.shader.Empty() ? kLitSurface : asset.shader.CStr())) {
            if (ImGui::Selectable(kLitSurface, asset.shader.Empty())) {
                Pick("shader", PropertyValue(String()));
            }
            for (const ShaderId name : _view.GetShaderNames()) {
                if (ImGui::Selectable(name.CStr(), name == asset.shader)) {
                    Pick("shader", PropertyValue(String(name.ToStringView())));
                }
            }
            ImGui::EndCombo();
        }
        if (!_view.GetShaderError().empty()) {
            DrawAssetWarning(_view.GetShaderError());
        }
        DrawEnum("Cull", "cull", asset.cull);
        DrawEnum("Blend", "blend", asset.blend);
        bool depthTest = asset.depthTest;
        if (ImGui::Checkbox("Depth test", &depthTest)) {
            Pick("depthTest", PropertyValue(depthTest));
        }
        ImGui::SameLine();
        bool depthWrite = asset.depthWrite;
        if (ImGui::Checkbox("Depth write", &depthWrite)) {
            Pick("depthWrite", PropertyValue(depthWrite));
        }
    }

    template <typename TEnum>
    void MaterialAssetInspector::DrawEnum(const char* label, StringView path, TEnum value) {
        if (const Optional<TEnum> picked = DrawEnumCombo(label, value)) {
            Pick(path, PropertyValue(String(EnumUtils<TEnum>::ToPoolString(*picked).ToStringView())));
        }
    }

    void MaterialAssetInspector::Pick(StringView path, const PropertyValue& value) {
        WriteHeld();
        ContentAddress address;
        address.path = String(path);
        const std::expected<void, ControlError> written = GetDocument()->Set(address, value);
        SetEditLine(written ? StringView() : StringView(written.error().message));
    }

    void MaterialAssetInspector::DrawParameters() {
        SectionTitle("Parameters");
        const Vector<MaterialEdits::ParameterRow>& rows = _view.GetParameters();
        for (size_t row = 0; row < rows.size(); ++row) {
            if (!rows[row].unknown) {
                DrawParameter(row);
            }
        }
    }

    void MaterialAssetInspector::DrawParameter(size_t row) {
        const MaterialEdits::ParameterRow& shown = _view.GetParameters()[row];
        const PoolString name = shown.values.name;
        const bool set = shown.set;  // Hold() may make the rows again
        MaterialParameter& values = _view.EditParameter(row);
        Array<float, 4> numbers = {values.x, values.y, values.z, values.w};
        const RowId field(name, "value");
        ImGui::PushID(field.text);
        bool changed = false;
        if (shown.color && shown.components >= 3) {
            // The file's own sRGB numbers, shown as they are written
            constexpr ImGuiColorEditFlags kFlags = ImGuiColorEditFlags_Float | ImGuiColorEditFlags_AlphaPreviewHalf;
            changed = shown.components == 3 ? ImGui::ColorEdit3("##value", numbers.data(), kFlags) : ImGui::ColorEdit4("##value", numbers.data(), kFlags);
        } else {
            const ScopedMonoFont mono;
            changed = ImGui::DragScalarN("##value", ImGuiDataType_Float, numbers.data(), static_cast<int>(shown.components), kDragSpeed);
        }
        ImGui::PopID();
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
        ImGui::TextUnformatted(name.CStr());
        if (changed) {
            values.x = numbers[0];
            values.y = numbers[1];
            values.z = numbers[2];
            values.w = numbers[3];
            Hold(row);
        }
        if (set) {
            ImGui::SameLine();
            if (IconButton(ICON_LC_ROTATE_CCW, "Back to the default of the shader", RowId(name, "reset").text)) {
                ResetParameter(name);
            }
        }
    }

    void MaterialAssetInspector::DrawTextures() {
        SectionTitle("Textures");
        const bool isSprite = _preview->IsSpriteMaterial();
        for (const MaterialEdits::TextureRow& row : _view.GetTextures()) {
            // A file that sets the drawn texture all the same keeps its row, for the button that takes it out
            const bool isTheEngines = isSprite && !row.set && row.item.name == Ids::drawnTexture;
            if (!row.unknown && !isTheEngines) {
                DrawTexture(row);
                // Where nothing reads the wraps there is nothing to pick
                if (!isSprite && row.item.spriteId.Empty() && !row.item.texturePath.Empty()) {
                    DrawWraps(row.item);
                }
            }
        }
    }

    void MaterialAssetInspector::DrawTexture(const MaterialEdits::TextureRow& row) {
        const PoolString name = row.item.name;
        ImGui::TextUnformatted(name.CStr());
        if (row.set) {
            ImGui::SameLine();
            if (IconButton(ICON_LC_ROTATE_CCW, "Take the picture out of the material", RowId(name, "reset").text)) {
                ResetTexture(name);
            }
        }
        // A sprite wins over a path, so a pick of one source takes the other away: what was picked is what draws
        const float width = ImGui::CalcItemWidth();
        const Optional<PoolString> path = DrawAssetPicker(RowId(name, "texture").text, AssetKind::Texture, row.item.texturePath.ToStringView());
        ContinueFieldAfterPicker(width);
        ImGui::PushID(RowId(name, "path").text);
        DrawPickedValue("Texture", row.item.texturePath.ToStringView());
        ImGui::PopID();
        const Optional<PoolString> sprite = DrawSpritePicker(RowId(name, "sprite").text, row.item.spriteId.ToStringView());
        ContinueFieldAfterPicker(width);
        ImGui::PushID(RowId(name, "spriteName").text);
        DrawPickedValue("Sprite", row.item.spriteId.ToStringView());
        ImGui::PopID();
        if (path || sprite) {
            MaterialTexture item = row.item;
            if (path) {
                item.texturePath = *path;
                item.spriteId = path->Empty() ? item.spriteId : PoolString{};
            } else {
                item.spriteId = *sprite;
                item.texturePath = sprite->Empty() ? item.texturePath : PoolString{};
            }
            MaterialAsset asset = TakeAsset();
            MaterialEdits::PutItem(asset, item);
            Write(std::move(asset), Format("textures.{}", name.ToStringView()));
        }
    }

    void MaterialAssetInspector::DrawWraps(const MaterialTexture& item) {
        ImGui::PushID(RowId(item.name, "wrap").text);
        DrawWrap("Wrap U", item.name, "wrapU", item.wrapU);
        DrawWrap("Wrap V", item.name, "wrapV", item.wrapV);
        ImGui::PopID();
    }

    void MaterialAssetInspector::DrawWrap(const char* label, PoolString texture, StringView field, TextureWrap value) {
        // Not DrawEnum(), whose path every frame would have to build
        if (const Optional<TextureWrap> picked = DrawEnumCombo(label, value)) {
            Pick(Format("textures.{}.{}", texture.ToStringView(), field), PropertyValue(String(EnumUtils<TextureWrap>::ToPoolString(*picked).ToStringView())));
        }
    }

    void MaterialAssetInspector::DrawUnknown() {
        bool titled = false;
        const auto title = [&titled] {
            if (!titled) {
                SectionTitle("Not in the shader");
                titled = true;
            }
        };
        for (const MaterialEdits::ParameterRow& row : _view.GetParameters()) {
            if (row.unknown) {
                title();
                const PoolString name = row.values.name;
                if (IconButton(ICON_LC_TRASH_2, "Take the value out of the file", RowId(name, "remove").text)) {
                    ResetParameter(name);
                }
                ImGui::SameLine();
                ImGui::Text("%s  %g %g %g %g", name.CStr(), row.values.x, row.values.y, row.values.z, row.values.w);
            }
        }
        for (const MaterialEdits::TextureRow& row : _view.GetTextures()) {
            if (row.unknown) {
                title();
                const PoolString name = row.item.name;
                if (IconButton(ICON_LC_TRASH_2, "Take the picture out of the file", RowId(name, "remove").text)) {
                    ResetTexture(name);
                }
                ImGui::SameLine();
                ImGui::Text("%s  %s", name.CStr(), row.item.spriteId.Empty() ? row.item.texturePath.CStr() : row.item.spriteId.CStr());
            }
        }
    }

    void MaterialAssetInspector::Hold(size_t row) {
        const MaterialParameter values = _view.GetParameters()[row].values;
        String path = Format("parameters.{}", values.name.ToStringView());
        // A press on another field takes over from this one with no frame of no active item between, so FinishGesture() wrote nothing
        if (_held && _heldPath != path) {
            WriteHeld();
            // The next change builds on what was written, and the next Draw() would take a stale view for another writer's
            _view.Sync(*GetDocument());
            if (row < _view.GetParameters().size() && _view.GetParameters()[row].values.name == values.name) {
                _view.EditParameter(row) = values;
            }
        }
        if (!_held) {
            _held = _view.GetAsset();
            _heldPath = eastl::move(path);
        }
        MaterialEdits::PutItem(*_held, values);
        _heldItem = FindChangeOwner(_heldBeforeWidgets);
        SetEditLine({});
        GetDocument()->Preview(*_held);
    }

    void MaterialAssetInspector::FinishGesture() {
        if (!ImGui::IsAnyItemActive()) {
            WriteHeld();
        }
    }

    void MaterialAssetInspector::WriteHeld() {
        if (_held) {
            Write(TakeAsset(), _heldPath);
        }
    }

    MaterialAsset MaterialAssetInspector::TakeAsset() {
        MaterialAsset asset = _held ? std::move(*_held) : _view.GetAsset();
        _held.reset();
        return asset;
    }

    void MaterialAssetInspector::DropGesture() {
        if (_held) {
            _held.reset();
            TakeBack();
        }
    }

    void MaterialAssetInspector::Write(MaterialAsset asset, StringView path) {
        if (const std::expected<void, ControlError> fresh = GetDocument()->Refresh(); !fresh) {
            SetEditLine(fresh.error().message);
            TakeBack();
            return;
        }
        // Another writer wins: the view is made again from what it wrote, which the resource shows already
        if (GetDocument()->GetRevision() != _view.GetRevision()) {
            return;
        }
        const std::expected<void, ControlError> written = GetDocument()->Write(std::move(asset), path);
        SetEditLine(written ? StringView() : StringView(written.error().message));
        if (!written) {
            TakeBack();
        }
    }

    void MaterialAssetInspector::TakeBack() {
        GetDocument()->Preview(GetDocument()->GetAsset());
        _view.Invalidate();
    }

    void MaterialAssetInspector::ResetParameter(PoolString name) {
        MaterialAsset asset = TakeAsset();
        MaterialEdits::RemoveParameter(asset, name);
        Write(std::move(asset), Format("parameters.{}", name.ToStringView()));
    }

    void MaterialAssetInspector::ResetTexture(PoolString name) {
        MaterialAsset asset = TakeAsset();
        MaterialEdits::RemoveTexture(asset, name);
        Write(std::move(asset), Format("textures.{}", name.ToStringView()));
    }

}  // namespace BECore
