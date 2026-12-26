#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/PanelShell/PanelDock.h>
#include <cstdint>

namespace BECore {

    class AgentChanges;

    /**
     * @brief The tabs at the left edge of the editor: one per panel of PanelShellModel::GetRail, the open ones marked
     *
     * A child of the current window, so it is neither draggable nor part of `imgui.ini`. A tab emits the panel's own command, so a person and an agent
     * take one path; a panel with none (a document's) is pressed on the dock. The last button, "All", emits `view.allPanels`. ImGui calls: a frame in
     * progress is required.
     */
    class PanelRail {
    public:
        /// The width at the current font: of the longest label of "All" and the catalogued panels, so that it does not move when a panel opens
        [[nodiscard]] float GetWidth();

        /// Draws the child of height @p height at the cursor and acts on the tab that was pressed
        void Draw(PanelDock& dock, float height);

        /// The number the tab of @p panel carries: of the changes that wait for the person in @p changes, the nodes on the Scene Editor's tab and the files
        /// on the Files panel's; 0 for no number
        [[nodiscard]] static size_t ChangeCountOf(PoolString panel, const AgentChanges& changes);

    private:
        uint64_t _catalogVersion = 0;
        float _fontSize = 0.0f;
        float _labelWidth = 0.0f;
    };

}  // namespace BECore
