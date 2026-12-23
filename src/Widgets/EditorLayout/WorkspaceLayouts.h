#pragma once

#include <Widgets/EditorLayout/Workspaces.h>
#include <imgui.h>

namespace BECore {

    /// Replaces the dock tree of @p dockspaceId, @p size large, with the ready layout @p ready and docks its windows (a window it does not dock is
    /// undocked). Call between ImGui::NewFrame and the DockSpace() of the id
    void BuildWorkspaceLayout(ImGuiID dockspaceId, ImVec2 size, const ReadyWorkspace& ready);

}  // namespace BECore
