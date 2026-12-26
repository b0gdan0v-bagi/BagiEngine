#include "PanelHeader.h"

#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/PanelShell/PanelCatalog.h>
#include <Widgets/EditorLayout/PanelShell/PanelShellModel.h>
#include <Widgets/Icons/IconsLucide.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        struct HeaderButton {
            const char* label;  // what the control API finds it by
            const char* icon;
            const char* tooltip;
            PoolString command;
            PanelPlace place;  // where it sends the panel; Default: it pins the tab
        };

        /// The buttons one panel has, in the order they are drawn
        struct HeaderButtons {
            Span<const HeaderButton> all;
            PanelPlace current = PanelPlace::Default;
            bool pinned = false;

            [[nodiscard]] bool Has(const HeaderButton& button) const {
                return button.place == PanelPlace::Default ? !pinned : button.place != current;
            }

            /// The room of the buttons, each @p side wide
            [[nodiscard]] float GetWidth(float side) const {
                const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
                float width = -spacing;
                for (const HeaderButton& button : all) {
                    if (Has(button)) {
                        width += side + spacing;
                    }
                }
                return ImMax(width, 0.0f);
            }
        };

        /// The icon over the last item, and its tooltip
        void DecorateButton(const HeaderButton& button) {
            const bool hovered = ImGui::IsItemHovered();
            const ImVec2 min = ImGui::GetItemRectMin();
            const ImVec2 max = ImGui::GetItemRectMax();
            const ImVec2 glyph = ImGui::CalcTextSize(button.icon);
            const ImVec2 position = ImTrunc(ImVec2((min.x + max.x - glyph.x) * 0.5f, (min.y + max.y - glyph.y) * 0.5f));
            ImGui::GetWindowDrawList()->AddText(position, ImGui::GetColorU32(hovered ? ImGuiCol_Text : ImGuiCol_TextDisabled), button.icon);
            ImGui::SetItemTooltip("%s", button.tooltip);
        }

        /// The buttons as items of @p window from @p position, seen by neither the layout of its content nor keyboard navigation; the one pressed, or null
        const HeaderButton* DrawButtons(ImGuiWindow& window, const HeaderButtons& buttons, ImVec2 position, float side) {
            ImGuiWindowTempData& layout = window.DC;
            const ImVec2 cursorPos = layout.CursorPos;
            const ImVec2 cursorPosPrevLine = layout.CursorPosPrevLine;
            const ImVec2 cursorMaxPos = layout.CursorMaxPos;
            const ImVec2 idealMaxPos = layout.IdealMaxPos;
            const ImVec2 currLineSize = layout.CurrLineSize;
            const ImVec2 prevLineSize = layout.PrevLineSize;
            const float currLineTextBaseOffset = layout.CurrLineTextBaseOffset;
            const float prevLineTextBaseOffset = layout.PrevLineTextBaseOffset;
            const bool isSameLine = layout.IsSameLine;
            const bool isSetPos = layout.IsSetPos;
            // A collapsed window skips its items but shows its title bar
            const bool skipItems = std::exchange(window.SkipItems, false);

            // As ImGui's own title buttons: a press gives the window no focus, and keyboard navigation does not start here
            ImGui::PushItemFlag(ImGuiItemFlags_NoFocus, true);
            ImGui::PushItemFlag(ImGuiItemFlags_NoNavDefaultFocus, true);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            const HeaderButton* pressed = nullptr;
            for (const HeaderButton& button : buttons.all) {
                if (!buttons.Has(button)) {
                    continue;
                }
                ImGui::SetCursorScreenPos(position);
                if (ImGui::Button(button.label, ImVec2(side, side))) {
                    pressed = &button;
                }
                DecorateButton(button);
                position.x += side + ImGui::GetStyle().ItemInnerSpacing.x;
            }
            ImGui::PopStyleColor();
            ImGui::PopItemFlag();
            ImGui::PopItemFlag();

            window.SkipItems = skipItems;
            layout.CursorPos = cursorPos;
            layout.CursorPosPrevLine = cursorPosPrevLine;
            layout.CursorMaxPos = cursorMaxPos;
            layout.IdealMaxPos = idealMaxPos;
            layout.CurrLineSize = currLineSize;
            layout.PrevLineSize = prevLineSize;
            layout.CurrLineTextBaseOffset = currLineTextBaseOffset;
            layout.PrevLineTextBaseOffset = prevLineTextBaseOffset;
            layout.IsSameLine = isSameLine;
            layout.IsSetPos = isSetPos;
            return pressed;
        }

        /// At the right end of the node's tab bar, which an empty trailing item keeps free of tabs
        const HeaderButton* DrawInTabBar(ImGuiDockNode& node, const HeaderButtons& buttons) {
            // A node with a hidden tab bar, or in a host that draws nothing this frame, has no line to put them on
            if (node.IsHiddenTabBar() || node.IsNoTabBar() || node.TabBar == nullptr || node.HostWindow == nullptr || node.HostWindow->SkipItems ||
                node.TabBar->CurrFrameVisible != ImGui::GetFrameCount() || !ImGui::DockNodeBeginAmendTabBar(&node)) {
                return nullptr;
            }
            const ImGuiStyle& style = ImGui::GetStyle();
            const float side = ImGui::GetFrameHeight();
            const float width = buttons.GetWidth(side);
            // The tabs at their full width, so that the empty item never keeps a shrunk tab shrunk
            float tabs = 0.0f;
            for (const ImGuiTabItem& tab : node.TabBar->Tabs) {
                if ((tab.Flags & (ImGuiTabItemFlags_SectionMask_ | ImGuiTabItemFlags_Button)) == 0) {
                    tabs += ImMax(tab.ContentWidth, style.TabMinWidthBase) + style.ItemInnerSpacing.x;
                }
            }
            const float room = node.TabBar->BarRect.GetWidth() - tabs - width - style.ItemInnerSpacing.x;
            ImGui::TabItemSpacing("##panelHeaderSpace", ImGuiTabItemFlags_Trailing, width + ImMax(ImTrunc(room), 0.0f));
            // Buttons and not tab items, whose labels the item index of the control API does not get
            const HeaderButton* const pressed = DrawButtons(*ImGui::GetCurrentWindow(), buttons, ImVec2(node.TabBar->BarRect.Max.x - width, node.TabBar->BarRect.Min.y), side);
            ImGui::DockNodeEndAmendTabBar();
            return pressed;
        }

        /// In the title bar, left of ImGui's own buttons
        const HeaderButton* DrawInTitleBar(ImGuiWindow& window, const HeaderButtons& buttons) {
            if ((window.Flags & ImGuiWindowFlags_NoTitleBar) != 0 || (window.SkipItems && !window.Collapsed)) {
                return nullptr;
            }
            const ImGuiStyle& style = ImGui::GetStyle();
            const float side = ImGui::GetFontSize();
            const float spacing = style.ItemInnerSpacing.x;
            const ImRect bar = window.TitleBarRect();
            float right = bar.Max.x - style.FramePadding.x;
            if (window.HasCloseButton) {
                right -= side + spacing;
            }
            if ((window.Flags & ImGuiWindowFlags_NoCollapse) == 0 && style.WindowMenuButtonPosition == ImGuiDir_Right) {
                right -= side + spacing;
            }
            const float left = right - buttons.GetWidth(side);

            ImGui::PushClipRect(bar.Min, bar.Max, false);
            // A long title must not show through the buttons
            ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(left - spacing, bar.Min.y + style.WindowBorderSize), ImVec2(right, bar.Max.y - style.WindowBorderSize),
                                                      ImGui::GetColorU32(ImGuiCol_TitleBg));
            const HeaderButton* const pressed = DrawButtons(window, buttons, ImVec2(left, bar.Min.y + style.FramePadding.y), side);
            ImGui::PopClipRect();
            return pressed;
        }

    }  // namespace

    void PanelHeader::Draw(const PanelShellModel& model, PoolString panel) {
        using namespace EditorCommandIds;
        static const HeaderButton kButtons[] = {
            {"##panelLeft", ICON_LC_PANEL_LEFT, "Move to the left", kViewMovePanelLeft, PanelPlace::Left},
            {"##panelBottom", ICON_LC_PANEL_BOTTOM, "Move under the viewport", kViewMovePanelBottom, PanelPlace::Bottom},
            {"##panelRight", ICON_LC_PANEL_RIGHT, "Move to the right", kViewMovePanelRight, PanelPlace::Right},
            {"##panelWindow", ICON_LC_PICTURE_IN_PICTURE_2, "Move into a window", kViewMovePanelWindow, PanelPlace::Window},
            {"##panelPin", ICON_LC_PIN, "Pin the tab on the left", kViewPinPanel, PanelPlace::Default},
        };
        if (PanelCatalog::GetInstance().Find(panel) == nullptr) {
            return;
        }
        const HeaderButtons buttons{{kButtons, eastl::size(kButtons)}, model.GetPlace(panel), model.IsPinned(panel)};
        ImGuiWindow& window = *ImGui::GetCurrentWindow();
        const HeaderButton* pressed = nullptr;
        if (window.DockIsActive && window.DockNode != nullptr) {
            // The tabs behind it share the line, so only the one that is seen has buttons on it
            if (window.DockNode->VisibleWindow == &window) {
                pressed = DrawInTabBar(*window.DockNode, buttons);
            }
        } else {
            pressed = DrawInTitleBar(window, buttons);
        }
        if (pressed != nullptr) {
            EditorCommandEvent::Emit(pressed->command, String(panel.ToStringView()));
        }
    }

}  // namespace BECore
