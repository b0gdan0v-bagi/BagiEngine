#include "MaterialAssetInspector.h"

#include <BECore/Renderer/BlendMode.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Material/MaterialDocument.h>
#include <Widgets/AssetInspector/AssetInspectorText.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr const char* kLitSurface = "(lit surface)";

    }  // namespace

    MaterialAssetInspector::MaterialAssetInspector(const AssetInspectorContext& context) : XmlDocumentAssetInspector(context, EditorDocumentKind::Material) {}

    MaterialDocument* MaterialAssetInspector::GetDocument() const {
        return static_cast<MaterialDocument*>(GetFile());
    }

    void MaterialAssetInspector::Draw() {
        if (!BeginDocument()) {
            return;
        }
        _view.Sync(*GetDocument());
        ImGui::PushID("materialAsset");
        const bool save = DrawToolbar("Write the unsaved changes to the material file");
        // A file that no longer reads takes no edit
        ImGui::BeginDisabled(!TakesSteps());
        DrawState();
        ImGui::EndDisabled();
        ImGui::PopID();
        if (save) {
            Save();
        }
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
        if (!ImGui::BeginCombo(label, EnumUtils<TEnum>::ToPoolString(value).CStr())) {
            return;
        }
        for (const TEnum other : EnumUtils<TEnum>::Values()) {
            const PoolString name = EnumUtils<TEnum>::ToPoolString(other);
            if (ImGui::Selectable(name.CStr(), other == value)) {
                Pick(path, PropertyValue(String(name.ToStringView())));
            }
        }
        ImGui::EndCombo();
    }

    void MaterialAssetInspector::Pick(StringView path, const PropertyValue& value) {
        ContentAddress address;
        address.path = String(path);
        const std::expected<void, ControlError> written = GetDocument()->Set(address, value);
        SetEditLine(written ? StringView() : StringView(written.error().message));
    }

}  // namespace BECore
