#include "AssetInspectorText.h"

#include <Widgets/ImGuiTheme.h>
#include <imgui.h>

namespace BECore {

    void DrawAssetLine(const ImVec4& color, StringView text) {
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(text.data(), text.data() + text.size());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }

    void DrawAssetWarning(StringView text) {
        DrawAssetLine(GetImGuiPalette().warning, text);
    }

}  // namespace BECore
