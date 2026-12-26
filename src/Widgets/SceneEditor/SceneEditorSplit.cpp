#include "SceneEditorSplit.h"

#include <EASTL/algorithm.h>
#include <cfloat>
#include <imgui.h>

namespace BECore::SceneEditorSplit {

    namespace {

        /// Neither child is dragged or squeezed below this many widget rows; a window too low for both scrolls
        constexpr float kMinRows = 5.0f;

        float MinHeight() {
            return ImGui::GetFrameHeightWithSpacing() * kMinRows + ImGui::GetStyle().WindowPadding.y * 2.0f;
        }

        constexpr ImGuiChildFlags kChildFlags = ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding;

    }  // namespace

    void BeginHierarchy() {
        const float free = ImGui::GetContentRegionAvail().y - ImGui::GetStyle().ItemSpacing.y;
        const float minHeight = MinHeight();
        ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, minHeight), ImVec2(FLT_MAX, eastl::max(minHeight, free - minHeight)));
        ImGui::BeginChild("##hierarchy", ImVec2(0.0f, free * 0.5f), kChildFlags | ImGuiChildFlags_ResizeY);
    }

    void BeginInspector() {
        ImGui::BeginChild("##inspector", ImVec2(0.0f, eastl::max(ImGui::GetContentRegionAvail().y, MinHeight())), kChildFlags);
    }

}  // namespace BECore::SceneEditorSplit
