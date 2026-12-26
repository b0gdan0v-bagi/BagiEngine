#include "MainToolbar.h"

#include <Widgets/AppPanel/AppEditorCommands.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/EditorLayout/IEditorLayoutHost.h>
#include <Widgets/EditorLayout/ReleaseCheck.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/PanelBars.h>
#include <Widgets/PanelAssets/PanelDrawSupport.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr ImGuiWindowFlags kBarWindowFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings;
        constexpr StringView kBarAsset = "MainToolbarPanel";
        constexpr StringView kMenuAsset = "MainMenuPanel";
        constexpr StringView kScenesAsset = "ScenesPanel";
        constexpr const char* kMenuButtonId = "mainMenu";
        constexpr const char* kMenuPopup = "##mainMenuPopup";
        constexpr float kUpdateDotRadiusInEm = 0.2f;

    }  // namespace

    float MainToolbar::GetHeight() {
        return ImGui::GetFrameHeight() + ImGui::GetStyle().WindowPadding.y * 2.0f;
    }

    void MainToolbar::Draw() {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, GetImGuiPalette().panelBg);
        const bool visible = ImGui::BeginChild("##MainToolbar", ImVec2(0.0f, GetHeight()), ImGuiChildFlags_AlwaysUseWindowPadding, kBarWindowFlags);
        ImGui::PopStyleColor();
        if (visible) {
            DrawMenuButton();
            ImGui::SameLine();
            PanelBarsRegistry::Draw(kBarAsset);
        }
        ImGui::EndChild();
    }

    void MainToolbar::DrawMenuButton() {
        const bool offered = ReleaseCheck::GetInstance().GetOffer() != nullptr;
        if (IconButton(ICON_LC_MENU, offered ? "Menu: an update is available" : "Menu", kMenuButtonId)) {
            ImGui::OpenPopup(kMenuPopup);
        }
        const ImVec2 buttonMin = ImGui::GetItemRectMin();
        const ImVec2 buttonMax = ImGui::GetItemRectMax();
        if (offered) {
            const float radius = ImGui::GetFontSize() * kUpdateDotRadiusInEm;
            ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(buttonMax.x - radius, buttonMin.y + radius), radius, ImGui::GetColorU32(GetImGuiPalette().warning));
        }
        // Used only on the frame the popup appears, so it opens under its button
        ImGui::SetNextWindowPos(ImVec2(buttonMin.x, buttonMax.y), ImGuiCond_Appearing);
        if (ImGui::BeginPopup(kMenuPopup)) {
            PanelBarsRegistry::Draw(kMenuAsset);
            ImGui::EndPopup();
        }
    }

    void MainToolbar::DrawSceneSwitcher() {
        PanelBarsRegistry::Draw(kScenesAsset);
    }

    void MainToolbar::DrawAppWorkspaces() {
        const IEditorLayoutHost* const host = EditorLayoutHostRegistry::GetInstance().Get();
        if (host == nullptr) {
            return;
        }
        const Optional<WorkspaceId> active = host->GetActiveWorkspace();
        bool first = true;
        for (const WorkspaceId& workspace : host->GetAppWorkspaces()) {
            if (!first) {
                ImGui::SameLine();
            }
            first = false;
            const PanelDraw::ScopedButtonFill fill(PanelButtonFill::Muted, active == workspace);
            if (BlendedButton(workspace.name.CStr())) {
                EditorCommandEvent::Emit(MakeAppWorkspaceCommandId(workspace.name));
            }
            ImGui::SetItemTooltip("The %s workspace: opens its panels at their places", workspace.name.CStr());
        }
    }

}  // namespace BECore
