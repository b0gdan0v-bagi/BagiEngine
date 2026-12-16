#include "WorkspaceLayouts.h"

#include <Widgets/EditorLayout/EditorChatWindows.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        /// Whether something is docked in @p slot: an engine panel of the layout, or the chat windows when @p chats says there are any
        bool HasDock(const ReadyWorkspace& ready, WorkspaceSlot slot, bool chats) {
            if (chats && ready.chatSlot == slot) {
                return true;
            }
            for (const WorkspaceDock& dock : ready.docks) {
                if (dock.slot == slot) {
                    return true;
                }
            }
            return false;
        }

        /// The name the window of @p panel is docked by, null for a panel the table lacks
        const char* WindowOf(PoolString panel) {
            for (const WorkspacePanel& entry : GetWorkspacePanels()) {
                if (entry.id == panel) {
                    return entry.window.data();
                }
            }
            return nullptr;
        }

    }  // namespace

    void BuildWorkspaceLayout(ImGuiID dockspaceId, ImVec2 size, EditorWorkspace workspace) {
        const ReadyWorkspace& ready = GetReadyWorkspace(workspace);
        // With no chat window the slot does not exist: an empty node would take its share of the dock space
        const bool chats = ready.chatSlot && !EditorChatWindows::GetInstance().GetIds().empty();
        ImGui::DockBuilderRemoveNode(dockspaceId);
        ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dockspaceId, size);

        Array<ImGuiID, EnumUtils<WorkspaceSlot>::Count()> nodes{};
        const auto node = [&nodes](WorkspaceSlot slot) -> ImGuiID& { return nodes[static_cast<size_t>(slot)]; };
        // Splits @p ratio of the node of @p from off towards @p direction into the node of @p into; the rest stays the node of @p from
        const auto split = [&node](WorkspaceSlot from, ImGuiDir direction, float ratio, WorkspaceSlot into) {
            const ImGuiID parent = node(from);
            ImGui::DockBuilderSplitNode(parent, direction, ratio, &node(into), &node(from));
        };

        // The right column spans the whole height, so it is split off first
        node(WorkspaceSlot::Center) = dockspaceId;
        const bool right = HasDock(ready, WorkspaceSlot::Right, chats) || HasDock(ready, WorkspaceSlot::RightBottom, chats);
        if (right) {
            split(WorkspaceSlot::Center, ImGuiDir_Right, ready.rightWidth, WorkspaceSlot::Right);
        }
        if (HasDock(ready, WorkspaceSlot::Left, chats) || HasDock(ready, WorkspaceSlot::LeftBottom, chats)) {
            split(WorkspaceSlot::Center, ImGuiDir_Left, ready.leftWidth, WorkspaceSlot::Left);
        }
        if (HasDock(ready, WorkspaceSlot::LeftBottom, chats)) {
            split(WorkspaceSlot::Left, ImGuiDir_Down, ready.leftBottomHeight, WorkspaceSlot::LeftBottom);
        }
        if (HasDock(ready, WorkspaceSlot::CenterBottom, chats)) {
            split(WorkspaceSlot::Center, ImGuiDir_Down, ready.centerBottomHeight, WorkspaceSlot::CenterBottom);
        }
        if (HasDock(ready, WorkspaceSlot::RightBottom, chats)) {
            split(WorkspaceSlot::Right, ImGuiDir_Down, ready.rightBottomHeight, WorkspaceSlot::RightBottom);
        }

        for (const WorkspaceDock& dock : ready.docks) {
            if (const char* window = WindowOf(dock.panel)) {
                ImGui::DockBuilderDockWindow(window, node(dock.slot));
            }
        }
        if (chats) {
            // ImGui hashes only what follows `###`, so the later `Title###chat<id>` window finds this entry
            for (const String& id : EditorChatWindows::GetInstance().GetIds()) {
                ImGui::DockBuilderDockWindow(id.c_str(), node(*ready.chatSlot));
            }
        }
        ImGui::DockBuilderFinish(dockspaceId);
    }

}  // namespace BECore
