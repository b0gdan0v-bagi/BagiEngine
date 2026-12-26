#pragma once

#include <BECore/Utils/EnumUtils.h>
#include <cstdint>
#include <imgui.h>

namespace BECore {

    /// The colour roles of the editor's one theme: neutral dark greys, violet for the person and teal for an agent. Violet fills only what the person selected,
    /// focused or made active, teal marks only what a client of the control API changed, and no other fill takes either. The colours of panel
    /// chrome and of a status come from here (the warning of "(unsaved changes)"). A colour that tells data apart (stages,
    /// depths, findings, shapes, zone sites) or is drawn over a picture or a graph (guides, outlines, tints, grid and marker
    /// lines) is a named constant where it is drawn.
    struct ImGuiPalette {
        // Surfaces: the gaps between docked panels, a panel, a field sunk into it and a button or a scrollbar grab raised on it
        ImVec4 windowBg;
        ImVec4 panelBg;
        ImVec4 frameBg;
        ImVec4 raised;
        ImVec4 border;
        ImVec4 text;
        ImVec4 textDisabled;
        // Violet: what the person selected, focused or made active
        ImVec4 accent;
        ImVec4 accentHover;
        ImVec4 accentActive;
        ImVec4 accentMuted;  ///< A fill that sits behind text: a selected row, a pressed field
        ImVec4 agent;        ///< Teal: what a client of the control API changed
        ImVec4 modified;     ///< The neutral mark of a value that differs from its default
        // The frame of a number named after an axis is mixed with these
        ImVec4 axisX;
        ImVec4 axisY;
        ImVec4 axisZ;
        // Status
        ImVec4 success;
        ImVec4 warning;
        ImVec4 error;
    };

    /// The roles of the theme; a static table, so the reference stays valid
    const ImGuiPalette& GetImGuiPalette();

    /// The size set of the theme: Pointer is the stock look for a mouse, Touch has bigger frames, spacing and grabs for a finger (the Phone layout)
    CORE_ENUM(ImGuiSizeProfile, uint8_t, Pointer, Touch)

    /// How much larger the text is in the Touch profile than in Pointer. It multiplies the display's font scale (ImGuiStyle::FontScaleDpi), not the sizes
    inline constexpr float kTouchFontFactor = 1.15f;

    /// The factor of the font scale that @p profile asks for: 1 for Pointer, kTouchFontFactor for Touch
    [[nodiscard]] float GetImGuiFontFactor(ImGuiSizeProfile profile);

    /// The profile in force: one process-wide value, Pointer until the layout widget sets another (main thread only). ImGuiWidget applies it before
    /// each ImGui::NewFrame, so a change of profile shows in the next frame like a change of theme.
    [[nodiscard]] ImGuiSizeProfile GetActiveImGuiSizeProfile();

    void SetActiveImGuiSizeProfile(ImGuiSizeProfile profile);

    /// The size a Selectable row of a list or a table asks for: a frame high in the Touch profile (a finger needs a target as tall as a button), the text's own
    /// height (0) in Pointer. Needs a frame in progress (it reads the style).
    [[nodiscard]] ImVec2 TouchRowSize();

    /// ImGui gives a hovered row the neutral hover fill whether it is selected or not: while this lives, a hovered row that is @p selected stays violet
    class ScopedSelectedRowHover {
    public:
        explicit ScopedSelectedRowHover(bool selected);
        ~ScopedSelectedRowHover();
        ScopedSelectedRowHover(const ScopedSelectedRowHover&) = delete;
        ScopedSelectedRowHover& operator=(const ScopedSelectedRowHover&) = delete;

    private:
        bool _pushed = false;
    };

    /// The flags that make a tree node row as tall as a frame in the Touch profile (a node's own vertical padding is the small one without them), none in Pointer
    [[nodiscard]] ImGuiTreeNodeFlags TouchTreeNodeFlags();

    /// True on the frame the user chose the tree row just submitted, and not for a press on its arrow. A mouse chooses on the press; a finger on the release
    /// of a press the row still holds, because a press that turns into a scroll is let go by ImGuiTouchInput only after it passed the threshold. Call it
    /// right after the row's TreeNodeEx, on every frame.
    [[nodiscard]] bool IsTreeRowChosen();

    /// Sets the whole style: colours from the palette, rounding, padding and spacing from named constants of @p profile, all sizes scaled
    /// by @p uiScale (0, a negative or a non-finite value counts as 1). It starts from a fresh ImGuiStyle, so applying it
    /// again at a new scale or profile does not scale twice, and keeps only the font fields of @p style (FontSizeBase, FontScaleMain,
    /// FontScaleDpi), which belong to the user's preference and the window.
    void ApplyImGuiTheme(ImGuiStyle& style, float uiScale, ImGuiSizeProfile profile = ImGuiSizeProfile::Pointer);

}  // namespace BECore
