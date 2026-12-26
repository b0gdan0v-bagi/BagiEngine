#include "PanelRail.h"

#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/IconTable.h>
#include <Widgets/EditorLayout/PanelShell/PanelCatalog.h>
#include <Widgets/Feedback/AgentChanges.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/PanelDrawSupport.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        constexpr float kOpenMarkWidthInEm = 0.2f;
        /// A panel whose asset names no icon the table has
        constexpr const char* kNoIcon = ICON_LC_APP_WINDOW;
        constexpr const char* kAllLabel = "All";
        /// A larger number of changes is shown as this one with a plus
        constexpr size_t kMaxShownCount = 99;

        float TabHeight() {
            const ImGuiStyle& style = ImGui::GetStyle();
            return ImGui::GetFontSize() * 2.0f + style.ItemInnerSpacing.y + style.FramePadding.y * 2.0f;
        }

        /// @p count in the agent's colour at the right top of the last item; nothing at 0
        void DrawChangeCount(size_t count) {
            if (count == 0) {
                return;
            }
            Array<char, 8> text;
            const FormatResult number = FormatToN(text.data(), text.size(), "{}{}", ImMin(count, kMaxShownCount), count > kMaxShownCount ? "+" : "");
            const char* const end = text.data() + number.size;
            const ImGuiStyle& style = ImGui::GetStyle();
            const ImVec2 max = ImGui::GetItemRectMax();
            const float top = ImGui::GetItemRectMin().y + style.FramePadding.y;
            ImGui::PushStyleColor(ImGuiCol_Text, GetImGuiPalette().agent);
            ImGui::RenderText(ImVec2(max.x - ImGui::CalcTextSize(text.data(), end).x - style.FramePadding.y, top), text.data(), end, false);
            ImGui::PopStyleColor();
        }

        /// A button of @p label with @p icon over it. True on the frame of the press
        bool DrawTab(const char* id, const char* label, const char* icon, bool open, float width) {
            const ImGuiPalette& palette = GetImGuiPalette();
            const ImGuiStyle& style = ImGui::GetStyle();
            ImVec4 idle = palette.raised;
            idle.w = 0.0f;
            ImGui::PushStyleColor(ImGuiCol_Button, idle);
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(open ? ImGuiCol_Text : ImGuiCol_TextDisabled));
            // The label is the button's own text, which is what the control API finds it by; the icon is drawn over it
            ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.5f, 1.0f));
            ImGui::PushID(id);
            bool pressed = false;
            {
                const PanelDraw::ScopedButtonFill fill(PanelButtonFill::Muted, open);
                pressed = BlendedButton(label, width, TabHeight());
            }
            ImGui::PopID();
            ImGui::PopStyleVar();

            const ImVec2 min = ImGui::GetItemRectMin();
            const ImVec2 max = ImGui::GetItemRectMax();
            ImDrawList* const drawList = ImGui::GetWindowDrawList();
            drawList->AddText(ImVec2(ImTrunc((min.x + max.x - ImGui::CalcTextSize(icon).x) * 0.5f), min.y + style.FramePadding.y), ImGui::GetColorU32(ImGuiCol_Text), icon);
            if (open) {
                drawList->AddRectFilled(min, ImVec2(min.x + ImTrunc(ImGui::GetFontSize() * kOpenMarkWidthInEm), max.y), ImGui::GetColorU32(palette.accent));
            }
            ImGui::PopStyleColor(2);
            return pressed;
        }

    }  // namespace

    size_t PanelRail::ChangeCountOf(PoolString panel, const AgentChanges& changes) {
        if (panel == EditorPanelIds::kSceneEditor) {
            return changes.CountChangedNodes();
        }
        return panel == EditorPanelIds::kAssetBrowser ? changes.CountChangedFiles() : 0;
    }

    float PanelRail::GetWidth() {
        const PanelCatalog& catalog = PanelCatalog::GetInstance();
        const ImGuiStyle& style = ImGui::GetStyle();
        if (catalog.GetVersion() != _catalogVersion || ImGui::GetFontSize() != _fontSize) {
            _catalogVersion = catalog.GetVersion();
            _fontSize = ImGui::GetFontSize();
            // Never narrower than the icon's line is high
            _labelWidth = ImMax(_fontSize, ImGui::CalcTextSize(kAllLabel).x);
            for (const PanelCatalogEntry& entry : catalog.GetEntries()) {
                _labelWidth = ImMax(_labelWidth, ImGui::CalcTextSize(entry.label.c_str()).x);
            }
        }
        return ImCeil(_labelWidth) + style.FramePadding.x * 2.0f + style.FramePadding.y * 2.0f;
    }

    void PanelRail::Draw(PanelDock& dock, float height) {
        const float width = GetWidth();
        // A child of no height would take what is left
        if (height <= 0.0f) {
            ImGui::Dummy(ImVec2(width, 0.0f));
            return;
        }
        const ImGuiStyle& style = ImGui::GetStyle();
        const float padding = style.FramePadding.y;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padding, padding));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, GetImGuiPalette().panelBg);
        // No scrollbar, which would take the room of the labels: the wheel and a finger scroll a rail that is too low
        const bool visible = ImGui::BeginChild("##PanelRail", ImVec2(width, height), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings);
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        const PanelCatalogEntry* pressed = nullptr;
        bool allPressed = false;
        if (visible) {
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(style.ItemSpacing.x, padding * 0.5f));
            const float tabWidth = width - padding * 2.0f;
            const Span<const PoolString> rail = dock.GetModel().GetRail();
            for (size_t i = 0; i < rail.size(); ++i) {
                // A panel that left since the model was told of the panels has no tab
                const PanelCatalogEntry* const entry = PanelCatalog::GetInstance().Find(rail[i]);
                if (entry == nullptr || entry->panel == nullptr) {
                    continue;
                }
                if (i == dock.GetModel().GetPinnedCount() && i > 0) {
                    ImGui::Separator();
                }
                const char* const icon = FindIcon(StringView(entry->icon));
                if (DrawTab(entry->id.CStr(), entry->label.c_str(), icon != nullptr ? icon : kNoIcon, entry->panel->IsOpen(), tabWidth)) {
                    pressed = entry;
                }
                DrawChangeCount(ChangeCountOf(entry->id, AgentChanges::GetInstance()));
            }
            if (!rail.empty()) {
                ImGui::Separator();
            }
            allPressed = DrawTab("##allPanels", kAllLabel, ICON_LC_LAYOUT_GRID, false, tabWidth);
            ImGui::PopStyleVar();
        }
        ImGui::EndChild();

        // After the walk: the press may change what was walked
        if (allPressed) {
            EditorCommandEvent::Emit(EditorCommandIds::kViewAllPanels);
        }
        if (pressed == nullptr) {
            return;
        }
        if (pressed->command.empty()) {
            dock.Press(pressed->id);
        } else {
            EditorCommandEvent::Emit(PoolString::Intern(StringView(pressed->command)));
        }
    }

}  // namespace BECore
