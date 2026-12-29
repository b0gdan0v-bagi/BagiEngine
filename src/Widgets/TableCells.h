#pragma once

#include <BECore/Profiler/FrameStats/FrameStatsText.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>
#include <imgui.h>

namespace BECore {

    /// The height of a table of text rows that shows @p rows of them below its header
    inline float TableHeight(size_t rows) {
        const float rowHeight = ImGui::GetTextLineHeight() + ImGui::GetStyle().CellPadding.y * 2.0f;
        return rowHeight * static_cast<float>(rows + 1);
    }

    /// A column @p widthEm font sizes wide
    inline void FixedColumn(const char* label, float widthEm) {
        ImGui::TableSetupColumn(label, ImGuiTableColumnFlags_WidthFixed, widthEm * ImGui::GetFontSize());
    }

    // Each cell moves to the next column and fills it

    inline void TextCell(StringView text) {
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(text.data(), text.data() + text.size());
    }

    inline void NumberCell(uint64_t value) {
        ImGui::TableNextColumn();
        ImGui::Text("%llu", static_cast<unsigned long long>(value));
    }

    /// @p bytes as FormatBytes writes them
    inline void BytesCell(uint64_t bytes) {
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(FormatBytes(bytes).c_str());
    }

    /// Milliseconds with @p digits after the point
    inline void MsCell(double ms, int digits) {
        ImGui::TableNextColumn();
        ImGui::Text("%.*f", digits, ms);
    }

}  // namespace BECore
