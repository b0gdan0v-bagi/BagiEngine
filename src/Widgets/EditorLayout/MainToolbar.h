#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /**
     * @brief The one row at the top of the Desktop layout: the menu button and, beside it, the asset `MainToolbarPanel`.
     *
     * The buttons are the asset's (`config/panels/MainToolbarPanel.xml`, a `Bar` that `PanelBarsRegistry` hands over) and run editor commands. What is left here
     * is the child that frames them, its height and the panel colour, and the menu button, which opens a popup with the menus of the `Bar` asset
     * `MainMenuPanel`: it is drawn by C++, so an app's own toolbar asset cannot lose the menus. It is marked while a newer release is offered. ImGui calls, so a
     * frame in progress is required. The bar is a child of the window that is current, not a window of its own, so it is neither draggable nor part of the saved
     * layout. A game whose `WidgetsConfig.xml` does not list the toolbar asset gets the menu button alone.
     *
     * The other parts that are not the asset's are three slots: the app's workspaces, because their number is data, the scene switcher, which is a bar of its own
     * (`ScenesPanel`, with its model and its questions) and stands in the phone's bar too, and the search field (`FindField`), which the list opens over.
     */
    class MainToolbar {
    public:
        /// The height of the bar in ImGui units at the current font and theme: the frame height plus the padding of the theme
        [[nodiscard]] static float GetHeight();

        /// The `PanelSlot` of the asset that DrawAppWorkspaces fills; `EditorLayoutWidget` registers it
        static constexpr StringView kAppWorkspacesSlot = "appWorkspaces";

        /// The `PanelSlot` of the two top bars that DrawSceneSwitcher fills; `EditorLayoutWidget` registers it
        static constexpr StringView kSceneSwitcherSlot = "sceneSwitcher";

        /// The `PanelSlot` of the asset that the search field fills; `EditorLayoutWidget` registers it
        static constexpr StringView kFindFieldSlot = "findField";

        /// Draws the child across the width that is free, the menu button and the asset's buttons in it
        static void Draw();

        /// A button in a row per workspace the app declares (`IEditorLayoutHost::GetAppWorkspaces`), the active one filled; a click emits its command
        static void DrawAppWorkspaces();

        /// The bar `ScenesPanel`; nothing when no widget hosts it
        static void DrawSceneSwitcher();

    private:
        /// The menu button, the popup of the menus it opens and the mark of an offered release
        static void DrawMenuButton();
    };

}  // namespace BECore
