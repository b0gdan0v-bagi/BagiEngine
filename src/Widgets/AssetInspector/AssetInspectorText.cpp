#include "AssetInspectorText.h"

#include <EASTL/algorithm.h>
#include <Widgets/ImGuiTheme.h>
#include <cfloat>
#include <imgui.h>

namespace BECore {

    int AssetNameLength(StringView name) {
        return static_cast<int>(eastl::min(name.size(), kAssetNameInLabel));
    }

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

    bool BeginAssetList(const char* id, float lines) {
        ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, ImGui::GetTextLineHeightWithSpacing() * lines));
        return ImGui::BeginChild(id, ImVec2(0.0f, 0.0f), ImGuiChildFlags_AutoResizeY);
    }

}  // namespace BECore
