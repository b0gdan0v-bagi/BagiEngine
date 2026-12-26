#include "ImGuiTheme.h"

#include <Widgets/TouchGesture.h>
#include <cmath>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        constexpr ImVec4 Rgb(float r, float g, float b, float a = 1.0f) {
            return ImVec4(r, g, b, a);
        }

        constexpr ImGuiPalette kPalette{
            .windowBg = Rgb(0.169f, 0.169f, 0.173f),
            .panelBg = Rgb(0.212f, 0.212f, 0.216f),
            .frameBg = Rgb(0.161f, 0.161f, 0.165f),
            .raised = Rgb(0.290f, 0.290f, 0.298f),
            .border = Rgb(0.271f, 0.271f, 0.278f),
            .text = Rgb(0.890f, 0.890f, 0.882f),
            .textDisabled = Rgb(0.647f, 0.647f, 0.635f),
            .accent = Rgb(0.608f, 0.510f, 0.961f),
            .accentHover = Rgb(0.702f, 0.627f, 1.000f),
            .accentActive = Rgb(0.518f, 0.404f, 0.878f),
            .accentMuted = Rgb(0.290f, 0.263f, 0.404f),
            .agent = Rgb(0.271f, 0.749f, 0.776f),
            .modified = Rgb(0.557f, 0.557f, 0.545f),
            .axisX = Rgb(0.906f, 0.298f, 0.318f),
            .axisY = Rgb(0.357f, 0.757f, 0.290f),
            .axisZ = Rgb(0.263f, 0.525f, 0.957f),
            .success = Rgb(0.298f, 0.765f, 0.541f),
            .warning = Rgb(0.949f, 0.722f, 0.294f),
            .error = Rgb(0.937f, 0.357f, 0.357f),
        };

        // Rounding, padding and spacing in pixels at scale 1 (the stock ImGui values are 0..3 and 4..8)
        constexpr float kWindowRounding = 0.0f;  // an OS window of a floating viewport stays rectangular
        constexpr float kChildRounding = 4.0f;
        constexpr float kFrameRounding = 4.0f;
        constexpr float kPopupRounding = 6.0f;
        constexpr float kScrollbarRounding = 6.0f;
        constexpr float kGrabRounding = 4.0f;
        constexpr float kTabRounding = 5.0f;
        constexpr ImVec2 kWindowPadding{10.0f, 8.0f};
        constexpr ImVec2 kFramePadding{8.0f, 5.0f};
        constexpr ImVec2 kItemSpacing{8.0f, 6.0f};
        constexpr ImVec2 kItemInnerSpacing{6.0f, 5.0f};
        constexpr ImVec2 kCellPadding{6.0f, 4.0f};
        constexpr float kIndentSpacing = 18.0f;
        constexpr float kScrollbarSize = 13.0f;
        constexpr float kGrabMinSize = 12.0f;
        constexpr float kTabBarOverlineSize = 2.0f;
        constexpr float kDockingSeparatorSize = 3.0f;  // wide enough to read as a gap between panels
        // A section title starts where the content under it does, with room above and below in place of a line
        constexpr ImVec2 kSeparatorTextPadding{0.0f, 6.0f};

        // The Touch profile replaces these sizes (same unit): a frame is about 40 high with the font factor, a scrollbar and a grab are wide enough for a fingertip
        constexpr ImVec2 kTouchWindowPadding{12.0f, 10.0f};
        constexpr ImVec2 kTouchFramePadding{12.0f, 12.0f};
        constexpr ImVec2 kTouchItemSpacing{10.0f, 10.0f};
        constexpr ImVec2 kTouchItemInnerSpacing{8.0f, 8.0f};
        constexpr ImVec2 kTouchCellPadding{8.0f, 10.0f};
        constexpr float kTouchIndentSpacing = 24.0f;
        constexpr float kTouchScrollbarSize = 24.0f;
        constexpr float kTouchGrabMinSize = 28.0f;
        constexpr ImVec2 kTouchExtraPadding{6.0f, 6.0f};  ///< Widens the hit area of an item beyond its rectangle

        // Alphas of the colours that are meant to let what is behind show through
        constexpr float kDockingPreviewAlpha = 0.70f;
        constexpr float kTextSelectionAlpha = 0.45f;
        constexpr float kDimAlpha = 0.55f;
        constexpr float kRowAltAlpha = 0.03f;
        constexpr float kHeaderHoverAlpha = 0.10f;  ///< over a panel and over a popup, which has another surface

        constexpr float kHoverLift = 0.06f;       ///< how much lighter a hovered neutral fill is
        constexpr float kFieldHoverLift = 0.10f;  ///< a field is sunk, so the small lift would hide it in its panel
        constexpr float kPressedLift = 0.12f;

        constexpr ImVec4 WithAlpha(const ImVec4& colour, float alpha) {
            return ImVec4(colour.x, colour.y, colour.z, alpha);
        }

        constexpr float Clamp01(float value) {
            return value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
        }

        constexpr ImVec4 Lighter(const ImVec4& colour, float amount) {
            return ImVec4(Clamp01(colour.x + amount), Clamp01(colour.y + amount), Clamp01(colour.z + amount), colour.w);
        }

        void ApplyColours(ImGuiStyle& style) {
            const ImGuiPalette& p = kPalette;
            ImVec4* c = style.Colors;
            const ImVec4 transparent = WithAlpha(p.windowBg, 0.0f);
            const ImVec4 frameHovered = Lighter(p.frameBg, kFieldHoverLift);
            const ImVec4 raisedHovered = Lighter(p.raised, kHoverLift);
            const ImVec4 raisedPressed = Lighter(p.raised, kPressedLift);
            const ImVec4 popupBg = Lighter(p.panelBg, kHoverLift * 0.5f);

            c[ImGuiCol_Text] = p.text;
            c[ImGuiCol_TextDisabled] = p.textDisabled;
            c[ImGuiCol_WindowBg] = p.panelBg;
            c[ImGuiCol_ChildBg] = transparent;
            c[ImGuiCol_PopupBg] = popupBg;
            c[ImGuiCol_Border] = p.border;
            c[ImGuiCol_BorderShadow] = transparent;
            c[ImGuiCol_FrameBg] = p.frameBg;
            c[ImGuiCol_FrameBgHovered] = frameHovered;
            c[ImGuiCol_FrameBgActive] = p.accentMuted;
            c[ImGuiCol_TitleBg] = p.windowBg;
            c[ImGuiCol_TitleBgActive] = p.windowBg;
            c[ImGuiCol_TitleBgCollapsed] = p.windowBg;
            c[ImGuiCol_MenuBarBg] = p.windowBg;
            c[ImGuiCol_ScrollbarBg] = transparent;
            c[ImGuiCol_ScrollbarGrab] = p.raised;
            c[ImGuiCol_ScrollbarGrabHovered] = raisedPressed;
            c[ImGuiCol_ScrollbarGrabActive] = p.modified;
            c[ImGuiCol_CheckMark] = p.text;
            c[ImGuiCol_SliderGrab] = p.modified;
            c[ImGuiCol_SliderGrabActive] = p.accentHover;
            c[ImGuiCol_Button] = p.raised;
            c[ImGuiCol_ButtonHovered] = raisedHovered;
            c[ImGuiCol_ButtonActive] = raisedPressed;
            c[ImGuiCol_Header] = p.accentMuted;
            c[ImGuiCol_HeaderHovered] = WithAlpha(p.text, kHeaderHoverAlpha);
            c[ImGuiCol_HeaderActive] = Lighter(p.accentMuted, kHoverLift);
            c[ImGuiCol_Separator] = p.windowBg;
            c[ImGuiCol_SeparatorHovered] = p.accentHover;
            c[ImGuiCol_SeparatorActive] = p.accent;
            c[ImGuiCol_ResizeGrip] = p.raised;
            c[ImGuiCol_ResizeGripHovered] = p.accentHover;
            c[ImGuiCol_ResizeGripActive] = p.accent;
            c[ImGuiCol_InputTextCursor] = p.text;
            c[ImGuiCol_Tab] = p.windowBg;
            c[ImGuiCol_TabHovered] = p.raised;
            c[ImGuiCol_TabSelected] = p.panelBg;
            c[ImGuiCol_TabSelectedOverline] = p.accent;
            c[ImGuiCol_TabDimmed] = p.windowBg;
            c[ImGuiCol_TabDimmedSelected] = p.panelBg;
            c[ImGuiCol_TabDimmedSelectedOverline] = p.accentMuted;
            c[ImGuiCol_DockingPreview] = WithAlpha(p.accent, kDockingPreviewAlpha);
            c[ImGuiCol_DockingEmptyBg] = p.windowBg;
            c[ImGuiCol_PlotLines] = p.textDisabled;
            c[ImGuiCol_PlotLinesHovered] = p.warning;
            c[ImGuiCol_PlotHistogram] = raisedPressed;
            c[ImGuiCol_PlotHistogramHovered] = p.modified;
            c[ImGuiCol_TableHeaderBg] = Lighter(p.panelBg, kHoverLift);
            c[ImGuiCol_TableBorderStrong] = p.border;
            c[ImGuiCol_TableBorderLight] = WithAlpha(p.border, 0.6f);
            c[ImGuiCol_TableRowBg] = transparent;
            c[ImGuiCol_TableRowBgAlt] = WithAlpha(p.text, kRowAltAlpha);
            c[ImGuiCol_TextLink] = p.text;
            c[ImGuiCol_TextSelectedBg] = WithAlpha(p.accent, kTextSelectionAlpha);
            c[ImGuiCol_TreeLines] = p.border;
            c[ImGuiCol_DragDropTarget] = p.accentHover;
            c[ImGuiCol_DragDropTargetBg] = WithAlpha(p.accent, kTextSelectionAlpha * 0.5f);
            c[ImGuiCol_UnsavedMarker] = p.warning;
            c[ImGuiCol_NavCursor] = p.accentHover;
            c[ImGuiCol_NavWindowingHighlight] = WithAlpha(p.text, 0.7f);
            c[ImGuiCol_NavWindowingDimBg] = WithAlpha(p.windowBg, kDimAlpha);
            c[ImGuiCol_ModalWindowDimBg] = WithAlpha(p.windowBg, kDimAlpha);
        }

        void ApplySizes(ImGuiStyle& style, ImGuiSizeProfile profile) {
            style.WindowRounding = kWindowRounding;
            style.ChildRounding = kChildRounding;
            style.FrameRounding = kFrameRounding;
            style.PopupRounding = kPopupRounding;
            style.ScrollbarRounding = kScrollbarRounding;
            style.GrabRounding = kGrabRounding;
            style.TabRounding = kTabRounding;
            style.WindowPadding = kWindowPadding;
            style.FramePadding = kFramePadding;
            style.ItemSpacing = kItemSpacing;
            style.ItemInnerSpacing = kItemInnerSpacing;
            style.CellPadding = kCellPadding;
            style.IndentSpacing = kIndentSpacing;
            style.ScrollbarSize = kScrollbarSize;
            style.GrabMinSize = kGrabMinSize;
            style.TabBarOverlineSize = kTabBarOverlineSize;
            style.DockingSeparatorSize = kDockingSeparatorSize;
            // Spacing and the heading font part the sections of a panel, not lines. A child with borders needs
            // ImGuiChildFlags_AlwaysUseWindowPadding to keep its padding without one
            style.ChildBorderSize = 0.0f;
            style.SeparatorTextBorderSize = 0.0f;
            style.SeparatorTextPadding = kSeparatorTextPadding;

            if (profile == ImGuiSizeProfile::Touch) {
                style.WindowPadding = kTouchWindowPadding;
                style.FramePadding = kTouchFramePadding;
                style.ItemSpacing = kTouchItemSpacing;
                style.ItemInnerSpacing = kTouchItemInnerSpacing;
                style.CellPadding = kTouchCellPadding;
                style.IndentSpacing = kTouchIndentSpacing;
                style.ScrollbarSize = kTouchScrollbarSize;
                style.GrabMinSize = kTouchGrabMinSize;
                style.TouchExtraPadding = kTouchExtraPadding;
                // A finger has no hover: a tooltip opens when it is held still as long as it takes to be a right click
                style.HoverDelayNormal = kTouchLongPressSeconds;
                style.HoverFlagsForTooltipMouse = ImGuiHoveredFlags_Stationary | ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_AllowWhenDisabled;
            }
        }

        /// The key of `IsTreeRowChosen`'s note in a window's storage
        constexpr const char* kToggledRowKey = "##toggledTreeRow";

        ImGuiSizeProfile& ActiveProfile() {
            static ImGuiSizeProfile profile = ImGuiSizeProfile::Pointer;
            return profile;
        }

    }  // namespace

    const ImGuiPalette& GetImGuiPalette() {
        return kPalette;
    }

    float GetImGuiFontFactor(ImGuiSizeProfile profile) {
        return profile == ImGuiSizeProfile::Touch ? kTouchFontFactor : 1.0f;
    }

    ImGuiSizeProfile GetActiveImGuiSizeProfile() {
        return ActiveProfile();
    }

    void SetActiveImGuiSizeProfile(ImGuiSizeProfile profile) {
        ActiveProfile() = profile;
    }

    ImVec2 TouchRowSize() {
        return GetActiveImGuiSizeProfile() == ImGuiSizeProfile::Touch ? ImVec2(0.0f, ImGui::GetFrameHeight()) : ImVec2(0.0f, 0.0f);
    }

    ScopedSelectedRowHover::ScopedSelectedRowHover(bool selected) : _pushed(selected) {
        if (_pushed) {
            ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImGui::GetStyle().Colors[ImGuiCol_HeaderActive]);
        }
    }

    ScopedSelectedRowHover::~ScopedSelectedRowHover() {
        if (_pushed) {
            ImGui::PopStyleColor();
        }
    }

    ImGuiTreeNodeFlags TouchTreeNodeFlags() {
        return GetActiveImGuiSizeProfile() == ImGuiSizeProfile::Touch ? ImGuiTreeNodeFlags_FramePadding : ImGuiTreeNodeFlags_None;
    }

    bool IsTreeRowChosen() {
        if (ImGui::GetIO().MouseSource != ImGuiMouseSource_TouchScreen) {
            return ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen();
        }
        const ImGuiID row = ImGui::GetItemID();
        // The row whose arrow the press in progress has opened or closed, in the window's storage so it ends with the ImGui context. A hash of its own,
        // not `GetID`, which differs from one depth of the tree to the next
        ImGuiStorage* const storage = ImGui::GetStateStorage();
        const ImGuiID toggledKey = ImHashStr(kToggledRowKey);
        if (ImGui::IsItemToggledOpen()) {
            // Only a press has a release to swallow: a row a key opened holds nothing, and a note would swallow the next tap
            if (ImGui::IsItemActive()) {
                storage->SetInt(toggledKey, static_cast<int>(row));
            }
            return false;
        }
        if (!ImGui::IsItemDeactivated()) {
            return false;
        }
        const bool afterToggle = static_cast<ImGuiID>(storage->GetInt(toggledKey)) == row;
        storage->SetInt(toggledKey, 0);
        return !afterToggle && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && ImGui::IsItemHovered();
    }

    void ApplyImGuiTheme(ImGuiStyle& style, float uiScale, ImGuiSizeProfile profile) {
        if (!std::isfinite(uiScale) || uiScale <= 0.0f) {
            uiScale = 1.0f;
        }

        const float fontSizeBase = style.FontSizeBase;
        const float fontScaleMain = style.FontScaleMain;
        const float fontScaleDpi = style.FontScaleDpi;

        style = ImGuiStyle();
        ApplyColours(style);
        ApplySizes(style, profile);
        style.ScaleAllSizes(uiScale);

        style.FontSizeBase = fontSizeBase;
        style.FontScaleMain = fontScaleMain;
        style.FontScaleDpi = fontScaleDpi;
    }

}  // namespace BECore
