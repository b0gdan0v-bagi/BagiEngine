#include "TouchFlashDraw.h"

#include <Widgets/Feedback/AgentChanges.h>
#include <Widgets/Feedback/ControlClientLabel.h>
#include <Widgets/ImGuiTheme.h>

namespace BECore {

    namespace {

        /// Of a flash at its strongest: the text under the fill stays readable
        constexpr float kTouchFillOpacity = 0.4f;
        /// In font sizes, so the bar grows with the style's scale
        constexpr float kRowMarkWidth = 0.2f;
        /// Room for a line or a tooltip of a mark; a longer one is cut
        constexpr size_t kMarkTextSize = 192;

        /// @p text in the agent's colour with the field it is of in its tooltip
        void DrawMarkText(const char* text, const FormatResult& line, StringView field) {
            ImGui::PushStyleColor(ImGuiCol_Text, GetImGuiPalette().agent);
            ImGui::TextUnformatted(text, text + (line.truncated ? kMarkTextSize : line.size));
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("Field: %.*s", static_cast<int>(field.size()), field.data());
            }
        }

    }  // namespace

    void DrawRowMark(RowMark mark, float top, float bottom) {
        ImDrawList* const drawList = ImGui::GetWindowDrawList();
        const bool selection = mark == RowMark::Selection;
        const float width = ImGui::GetFontSize() * kRowMarkWidth;
        const float left = selection ? drawList->GetClipRectMin().x : drawList->GetClipRectMax().x - width;
        const ImVec4& colour = selection ? GetImGuiPalette().accent : GetImGuiPalette().agent;
        drawList->AddRectFilled({left, top}, {left + width, bottom}, ImGui::GetColorU32(colour));
    }

    void FillRectWithTouchFlash(const ImVec2& min, const ImVec2& max, float alpha) {
        if (alpha <= 0.0f) {
            return;
        }
        ImVec4 color = GetImGuiPalette().agent;
        color.w *= alpha * kTouchFillOpacity;
        ImGui::GetWindowDrawList()->AddRectFilled(min, max, ImGui::GetColorU32(color), ImGui::GetStyle().FrameRounding);
    }

    void FillItemWithTouchFlash(float alpha) {
        FillRectWithTouchFlash(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), alpha);
    }

    void DrawTouchMark(const ControlClient& client, StringView field, StringView prefix) {
        Array<char, kControlClientLabelSize> clientBuffer;
        const StringView name = ControlClientLabel(&client, clientBuffer);
        Array<char, kMarkTextSize> text;
        const FormatResult line = FormatToN(text.data(), text.size(), "{}{}changed: {}", prefix, prefix.empty() ? "" : " ", name);
        DrawMarkText(text.data(), line, field);
    }

    void DrawPendingMark(const AgentChangeRow& row, StringView prefix) {
        Array<char, kMarkTextSize> text;
        const StringView gap = prefix.empty() ? "" : " ";
        FormatResult line;
        if (row.action == EditAction::Write && row.hasValues) {
            const StringView before(row.before);
            line = FormatToN(text.data(), text.size(), "{}{}was {}{}", prefix, gap, before.substr(0, before.find('\n')), row.cut ? " ..." : "");
        } else {
            StringView what = "changed";
            if (row.action == EditAction::Add) {
                what = "added";
            } else if (row.action == EditAction::Remove) {
                what = "removed";
            } else if (row.action == EditAction::Move) {
                what = "moved";
            }
            line = FormatToN(text.data(), text.size(), "{}{}{}", prefix, gap, what);
        }
        DrawMarkText(text.data(), line, row.field);
    }

}  // namespace BECore
