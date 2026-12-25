#include "MainToolbar.h"

#include <Widgets/AppPanel/AppEditorCommands.h>
#include <Widgets/EditorLayout/IEditorLayoutHost.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/PanelBars.h>
#include <Widgets/PanelAssets/PanelDrawSupport.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr ImGuiWindowFlags kBarWindowFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings;
        constexpr StringView kBarAsset = "MainToolbarPanel";

    }  // namespace

    float MainToolbar::GetHeight() {
        return ImGui::GetFrameHeight() + ImGui::GetStyle().WindowPadding.y * 2.0f;
    }

    void MainToolbar::Draw() {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, GetImGuiPalette().panelBg);
        const bool visible = ImGui::BeginChild("##MainToolbar", ImVec2(0.0f, GetHeight()), ImGuiChildFlags_AlwaysUseWindowPadding, kBarWindowFlags);
        ImGui::PopStyleColor();
        if (visible) {
            PanelBarsRegistry::Draw(kBarAsset);
        }
        ImGui::EndChild();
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
