#include "AssetInspectorText.h"

#include <Widgets/ImGuiTheme.h>
#include <imgui.h>

namespace BECore {

    void DrawAssetWarning(StringView text) {
        ImGui::PushStyleColor(ImGuiCol_Text, GetImGuiPalette().warning);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(text.data(), text.data() + text.size());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }

}  // namespace BECore
