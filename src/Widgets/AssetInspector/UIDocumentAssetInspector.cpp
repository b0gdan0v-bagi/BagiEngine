#include "UIDocumentAssetInspector.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <EASTL/algorithm.h>
#include <Widgets/AssetInspector/AssetInspectorText.h>
#include <Widgets/TextureEditor/SpriteLibraryView.h>
#include <imgui.h>

namespace BECore {

    namespace {

        /// The screen keeps this much height in a window whose common part leaves it less
        constexpr float kScreenHeightEm = 18.0f;
        constexpr float kHalf = 0.5f;

    }  // namespace

    UIDocumentAssetInspector::UIDocumentAssetInspector(const AssetInspectorContext& context) : _preview(context.path) {}

    void UIDocumentAssetInspector::OnFileChanged() {
        _preview.Reload();
    }

    void UIDocumentAssetInspector::Draw() {
        bool portrait = _preview.IsPortrait();
        if (ImGui::Checkbox("Portrait", &portrait)) {
            _preview.SetPortrait(portrait);
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%u x %u", _preview.GetWidth(), _preview.GetHeight());

        // After the toggle and before the image: a target of the other shape goes in a frame that has not named it
        IRenderer* const renderer = CoreManager::GetRenderer().Get();
        if (renderer == nullptr) {
            _preview.ReleaseTarget();
            return;
        }
        const IRenderTarget* const target = _preview.Render(*renderer);
        const StringView problem = _preview.GetProblem();
        if (!problem.empty()) {
            DrawAssetWarning(problem);
        }
        if (target != nullptr) {
            DrawTarget(*target);
        } else if (problem.empty()) {
            DrawAssetWarning("The renderer cannot make a target to draw the screen into");
        }
    }

    void UIDocumentAssetInspector::DrawTarget(const IRenderTarget& target) {
        const float width = ImGui::GetContentRegionAvail().x;
        const float height = eastl::max(ImGui::GetContentRegionAvail().y, ImGui::GetFontSize() * kScreenHeightEm);
        const FitSize fit = FitInside(static_cast<float>(target.GetWidth()), static_cast<float>(target.GetHeight()), width, height, false);
        if (fit.w <= 0.0f || fit.h <= 0.0f) {
            return;
        }
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (width - fit.w) * kHalf);
        ImGui::Image(static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(target.GetImGuiTextureId())), ImVec2(fit.w, fit.h));
    }

}  // namespace BECore
