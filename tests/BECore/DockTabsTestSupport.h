#pragma once

#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    /// Docks the two windows, by their full names, into one floating node of @p size, so each is a tab of it. Docking has to be enabled
    inline void DockAsTabs(const char* first, const char* second, ImVec2 size) {
        const ImGuiID node = ImGui::DockBuilderAddNode();
        ImGui::DockBuilderSetNodePos(node, ImVec2(0.0f, 0.0f));
        ImGui::DockBuilderSetNodeSize(node, size);
        ImGui::DockBuilderDockWindow(first, node);
        ImGui::DockBuilderDockWindow(second, node);
        ImGui::DockBuilderFinish(node);
    }

    /// The middle of the tab of the docked window @p window, which has been drawn as a tab
    inline ImVec2 DockTabCenter(const char* window) {
        const ImGuiWindow* const found = ImGui::FindWindowByName(window);
        return found != nullptr ? found->DC.DockTabItemRect.GetCenter() : ImVec2(0.0f, 0.0f);
    }

}  // namespace BECore::Tests
