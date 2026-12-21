#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>
#include <imgui.h>

namespace BECore {

    /// How a window takes part in a paged layout (IsPagedLayout): a Page is one of the docked panels, of which Phone draws only the current one; a Floating window (an asset of the kind `Floating`) is
    /// drawn while it is open and keeps its title bar and close button
    CORE_ENUM(PhoneWindowRole, uint8_t, Page, Floating)

    /// The least height, in em, the content of a paged window is laid out in while an on-screen keyboard leaves it less: a landscape phone leaves a row or two,
    /// and a field laid out in no room is dropped by ImGui with what it types
    inline constexpr float kKeyboardPageMinHeightInEm = 16.0f;

    /// What the layout widget tells the windows in every frame of a paged layout: the panel that is the current page and the height of the bar the windows start under.
    /// Main thread; the windows come after the layout widget in the frame, so they read this frame's values
    void SetPhonePageArea(PoolString currentPage, float barHeight);

    /// Forgets the area, when the layout widget dies
    void ClearPhonePageArea();

    /**
     * @brief Asks, before the ImGui::Begin of the window of panel @p panelId, whether the layout in force draws it in this frame
     *
     * In the Desktop layout (GetActiveEditorLayout) it does nothing and answers true. In a paged layout it answers false for a panel that the Phone table hides and for a
     * Page that is not the current one: the caller then makes neither Begin nor End and goes on as for a window that ImGui did not draw (its models update, its open flag
     * stays). Otherwise it places the next window over the area under the bar, takes it out of every dock node and adds the flags that keep it there (no docking, moving,
     * resizing or collapsing, nothing saved to imgui.ini, and no title bar for a Page). Under a keyboard the content keeps at least
     * @ref kKeyboardPageMinHeightInEm and the window scrolls.
     */
    [[nodiscard]] bool BeginPhonePage(PoolString panelId, PhoneWindowRole role, ImGuiWindowFlags& flags);

    /**
     * @brief Whether the layout in force has no window for panel @p id, so a command must not open it: an open flag nobody sees would stay
     *
     * When it answers true it has said so in a toast that names @p title.
     */
    [[nodiscard]] bool RefusePanelInLayout(PoolString id, StringView title);

    /// The margin that keeps a popup of a paged layout off the edges of the work area, in em
    inline constexpr float kPhonePopupMarginEm = 0.5f;

    /// `ImGui::SetNextWindowSize(size, ImGuiCond_FirstUseEver)` in the Desktop layout, nothing in a paged one: it sizes its windows itself, and a later call would replace its size.
    /// Call it after BeginPhonePage answered true
    void SetNextDesktopWindowSize(ImVec2 size);

    /**
     * @brief Keeps the next popup or modal inside the work area of a paged layout: its size is at most the work size less @ref kPhonePopupMarginEm on each side
     *
     * Call it before the `BeginPopup` or `BeginPopupModal` of a window that sizes itself to its content (an auto-resize window or a fixed width). Nothing in Desktop.
     */
    void ConstrainNextPopup();

    /// The width of a popup that asks for @p desktopWidth: @p desktopWidth in Desktop, in a paged layout the smaller of it and the work width less the margins
    [[nodiscard]] float PhonePopupWidth(float desktopWidth);

    /// The position at which text of a popup window wraps (`PushTextWrapPos`, from the window's left edge) so that its lines stay inside the popup: @p desktopWidth in
    /// Desktop, in a paged layout the smaller of it and what is left of PhonePopupWidth() once the right window padding is taken
    [[nodiscard]] float PhonePopupWrapPos(float desktopWidth);

    /// The height of a child of a popup that asks for @p desktopHeight at the cursor: @p desktopHeight in Desktop, in a paged layout the smaller of it and what the work area has
    /// left under the cursor (a popup window being drawn), never less than a line: a child of height 0 would fill the rest
    [[nodiscard]] float PhonePopupHeight(float desktopHeight);

}  // namespace BECore
