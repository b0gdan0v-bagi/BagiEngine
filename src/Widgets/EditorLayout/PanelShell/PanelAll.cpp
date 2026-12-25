#include "PanelAll.h"

#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/EditorLayout/IconTable.h>
#include <Widgets/EditorLayout/PanelShell/PanelDock.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <cstdio>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        constexpr const char* kPopupId = "##AllPanels";
        constexpr float kColumnWidthInEm = 22.0f;
        constexpr float kColumnGapInEm = 1.5f;
        constexpr float kIconWidthInEm = 1.6f;
        constexpr float kOpenMarkWidthInEm = 0.2f;
        constexpr size_t kColumns = 2;
        constexpr size_t kLabelSize = 128;
        constexpr const char* kNoIcon = ICON_LC_APP_WINDOW;

        struct RowLayout {
            float width = 0.0f;  // of a column, the pin included
            float pinSide = 0.0f;
            float textLeft = 0.0f;

            /// The room of the title and the line
            [[nodiscard]] float GetTextWidth() const {
                return width - pinSide - ImGui::GetStyle().ItemInnerSpacing.x - textLeft;
            }
        };

        struct RowPress {
            const PanelListRow* chosen = nullptr;
            const PanelListRow* pin = nullptr;
        };

        float RowHeight(const PanelListRow& row, const RowLayout& layout) {
            const float line = row.line.empty() ? 0.0f : ImGui::CalcTextSize(row.line.c_str(), nullptr, false, layout.GetTextWidth()).y;
            return ImGui::GetFontSize() + line + ImGui::GetStyle().FramePadding.y;
        }

        /// Whether the row at @p index is the first of its group in the list
        bool StartsGroup(Span<const PanelListRow> rows, size_t index) {
            return index == 0 || rows[index].group != rows[index - 1].group;
        }

        /// The first row of the second column: the group whose start leaves the two columns closest to one height
        size_t SplitColumns(Span<const PanelListRow> rows, const Vector<float>& heights) {
            const float heading = ImGui::GetTextLineHeightWithSpacing();
            float total = 0.0f;
            for (size_t i = 0; i < rows.size(); ++i) {
                total += heights[i] + (StartsGroup(rows, i) ? heading : 0.0f);
            }
            float above = 0.0f;
            float best = total;
            size_t split = rows.size();
            for (size_t i = 0; i < rows.size(); ++i) {
                if (StartsGroup(rows, i)) {
                    if (const float taller = ImMax(above, total - above); i > 0 && taller < best) {
                        best = taller;
                        split = i;
                    }
                    above += heading;
                }
                above += heights[i];
            }
            return split;
        }

        void DrawRow(const PanelListRow& row, const RowLayout& layout, float height, RowPress& press) {
            const ImGuiStyle& style = ImGui::GetStyle();
            const ImGuiPalette& palette = GetImGuiPalette();
            ImGui::PushID(row.id.CStr());
            const ImVec2 min = ImGui::GetCursorScreenPos();
            // The label is the item's own text, which is what the control API finds it by; the row is drawn over it
            char label[kLabelSize];
            snprintf(label, sizeof(label), "%s##all", row.title.c_str());
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            if (ImGui::Selectable(label, false, ImGuiSelectableFlags_NoAutoClosePopups, ImVec2(layout.width - layout.pinSide - style.ItemInnerSpacing.x, height))) {
                press.chosen = &row;
            }
            ImGui::PopStyleColor();

            ImDrawList* const drawList = ImGui::GetWindowDrawList();
            const float fontSize = ImGui::GetFontSize();
            const char* const found = FindIcon(StringView(row.icon));
            drawList->AddText(min, ImGui::GetColorU32(ImGuiCol_Text), found != nullptr ? found : kNoIcon);
            drawList->AddText(ImVec2(min.x + layout.textLeft, min.y), ImGui::GetColorU32(ImGuiCol_Text), row.title.c_str());
            if (!row.line.empty()) {
                drawList->AddText(ImGui::GetFont(), fontSize, ImVec2(min.x + layout.textLeft, min.y + fontSize), ImGui::GetColorU32(ImGuiCol_TextDisabled), row.line.c_str(), nullptr,
                                  layout.GetTextWidth());
            }
            if (row.open) {
                const float mark = ImTrunc(fontSize * kOpenMarkWidthInEm);
                drawList->AddRectFilled(ImVec2(min.x - mark * 2.0f, min.y), ImVec2(min.x - mark, min.y + height), ImGui::GetColorU32(palette.accent));
            }

            ImGui::SameLine(0.0f, style.ItemInnerSpacing.x);
            if (row.pinned) {
                char pin[kLabelSize];
                snprintf(pin, sizeof(pin), "##pin.%s", row.id.CStr());
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
                if (ImGui::Button(pin, ImVec2(layout.pinSide, layout.pinSide))) {
                    press.pin = &row;
                }
                ImGui::PopStyleColor();
                ImGui::SetItemTooltip("%s", *row.pinned ? "Unpin the tab" : "Pin the tab on the left");
                const ImVec2 glyph = ImGui::CalcTextSize(ICON_LC_PIN);
                const ImVec2 low = ImGui::GetItemRectMin();
                const ImVec2 high = ImGui::GetItemRectMax();
                drawList->AddText(ImTrunc(ImVec2((low.x + high.x - glyph.x) * 0.5f, (low.y + high.y - glyph.y) * 0.5f)),
                                  ImGui::GetColorU32(*row.pinned ? palette.accent : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled)), ICON_LC_PIN);
            } else {
                ImGui::Dummy(ImVec2(layout.pinSide, layout.pinSide));
            }
            ImGui::PopID();
        }

        void DrawColumn(Span<const PanelListRow> rows, size_t first, size_t end, const RowLayout& layout, const Vector<float>& heights, RowPress& press) {
            ImGui::BeginGroup();
            for (size_t i = first; i < end; ++i) {
                if (StartsGroup(rows, i)) {
                    const ScopedHeadingFont font;
                    ImGui::TextDisabled("%s", rows[i].group.c_str());
                }
                DrawRow(rows[i], layout, heights[i], press);
            }
            ImGui::EndGroup();
        }

        /// Closes nothing: an open panel comes to the front, a closed one is opened by its command, or by the dock when it has none
        void Show(PanelDock& dock, const PanelListRow& row) {
            if (row.open) {
                ImGui::SetWindowFocus(row.window.c_str());
            } else if (row.command.empty()) {
                dock.Press(row.id);
            } else {
                EditorCommandEvent::Emit(PoolString::Intern(StringView(row.command)));
            }
        }

    }  // namespace

    void PanelAll::Draw(PanelDock& dock, const AppEditorTools* tools, ImVec2 position, float maxHeight) {
        if (_openRequested) {
            _openRequested = false;
            _query[0] = '\0';
            _focusQuery = true;
            ImGui::OpenPopup(kPopupId);
        }
        if (!ImGui::IsPopupOpen(kPopupId)) {
            return;
        }
        const ImGuiStyle& style = ImGui::GetStyle();
        const ImGuiViewport* const viewport = ImGui::GetMainViewport();
        const float fontSize = ImGui::GetFontSize();
        const float gap = fontSize * kColumnGapInEm;
        const float wanted = fontSize * kColumnWidthInEm * kColumns + gap + style.WindowPadding.x * 2.0f + style.ScrollbarSize;
        ImGui::SetNextWindowPos(position);
        ImGui::SetNextWindowSize(ImVec2(ImMin(wanted, viewport->WorkPos.x + viewport->WorkSize.x - position.x), 0.0f));
        ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, maxHeight));
        constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings;
        if (!ImGui::BeginPopup(kPopupId, flags)) {
            return;
        }
        if (_focusQuery) {
            _focusQuery = false;
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##panelQuery", "Find a panel", _query, sizeof(_query));
        _list.SetQuery(StringView(_query));
        _list.Update(dock.SyncModel(), tools);
        const Span<const PanelListRow> rows = _list.GetRows();

        RowPress press;
        ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, ImMax(maxHeight - ImGui::GetCursorPosY() - style.WindowPadding.y, fontSize)));
        if (ImGui::BeginChild("##panels", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AutoResizeY)) {
            if (rows.empty()) {
                ImGui::TextDisabled("No panel matches");
            }
            // The mark of an open panel stands left of its row
            const float indent = fontSize * kOpenMarkWidthInEm * 2.0f;
            ImGui::Indent(indent);
            const RowLayout layout{(ImGui::GetContentRegionAvail().x - gap - indent) / kColumns, ImGui::GetFrameHeight(), fontSize * kIconWidthInEm};
            _heights.resize(rows.size());
            for (size_t i = 0; i < rows.size(); ++i) {
                _heights[i] = RowHeight(rows[i], layout);
            }
            const size_t split = SplitColumns(rows, _heights);
            DrawColumn(rows, 0, split, layout, _heights, press);
            if (split < rows.size()) {
                ImGui::SameLine(0.0f, gap);
                DrawColumn(rows, split, rows.size(), layout, _heights, press);
            }
            ImGui::Unindent(indent);
        }
        ImGui::EndChild();

        // Esc in the search field would only leave the field
        if (press.chosen != nullptr || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();

        // After the popup: a command may open a popup of its own
        if (press.chosen != nullptr) {
            Show(dock, *press.chosen);
        } else if (press.pin != nullptr) {
            const PoolString command = *press.pin->pinned ? PoolString(EditorCommandIds::kViewUnpinPanel) : PoolString(EditorCommandIds::kViewPinPanel);
            EditorCommandEvent::Emit(command, String(press.pin->id.ToStringView()));
        }
    }

}  // namespace BECore
