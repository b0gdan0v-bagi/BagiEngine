#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>
#include <imgui.h>

namespace BECore {

    /// How a window takes part in the Phone layout: a Page is one of the docked panels, of which only the current one is drawn; a Floating window (an asset of the kind
    /// `Floating`) is drawn while it is open and keeps its title bar and close button
    CORE_ENUM(PhoneWindowRole, uint8_t, Page, Floating)

    /// What the layout widget tells the windows in every frame of the Phone layout: the panel that is the current page and the height of the bar the windows start under.
    /// Main thread; the windows come after the layout widget in the frame, so they read this frame's values
    void SetPhonePageArea(PoolString currentPage, float barHeight);

    /// Forgets the area, when the layout widget dies
    void ClearPhonePageArea();

    /**
     * @brief Asks, before the ImGui::Begin of the window of panel @p panelId, whether the Phone layout draws it in this frame
     *
     * In the Desktop layout (GetActiveEditorLayout) it does nothing and answers true. In the Phone layout it answers false for a panel that its table hides and for a Page
     * that is not the current one: the caller then makes neither Begin nor End and goes on as for a window that ImGui did not draw (its models update, its open flag stays).
     * Otherwise it places the next window over the area under the bar, takes it out of every dock node and adds the flags that keep it there (no docking, moving,
     * resizing or collapsing, nothing saved to imgui.ini, and no title bar for a Page).
     */
    [[nodiscard]] bool BeginPhonePage(PoolString panelId, PhoneWindowRole role, ImGuiWindowFlags& flags);

    /// `ImGui::SetNextWindowSize(size, ImGuiCond_FirstUseEver)` in the Desktop layout, nothing in Phone: it sizes its windows itself, and a later call would replace its size.
    /// Call it after BeginPhonePage answered true
    void SetNextDesktopWindowSize(ImVec2 size);

}  // namespace BECore
