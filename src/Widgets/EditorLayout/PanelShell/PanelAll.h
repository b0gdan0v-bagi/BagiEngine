#pragma once

#include <Widgets/EditorLayout/PanelShell/PanelList.h>
#include <cstddef>
#include <imgui.h>

namespace BECore {

    class AppEditorTools;
    class PanelDock;

    /// Longest query the search field of PanelAll takes
    inline constexpr size_t kMaxPanelQueryLength = 64;

    /// Shows the panel of a row of the list and closes nothing: an open one comes to the front, a closed one is opened by its command, or by the dock when it has none
    void ShowListedPanel(PanelDock& dock, const PanelListRow& row);

    /**
     * @brief "All": a popup with every panel of PanelList in two columns of groups, a search field and a pin per row
     *
     * A press on a row opens its panel where it was left, or brings an open one to the front, and closes the popup; a press on a pin keeps it. It takes the
     * path a person and an agent share: the panel's command and `view.pinPanel` / `view.unpinPanel`. ImGui calls: a frame in progress is required.
     */
    class PanelAll {
    public:
        /// The next Draw opens the popup with an empty search, which has the keyboard
        void Open() {
            _openRequested = true;
        }

        /// In the window that owns the popup, every frame: draws it at @p position, no higher than @p maxHeight, and acts on what was pressed
        void Draw(PanelDock& dock, const AppEditorTools* tools, ImVec2 position, float maxHeight);

    private:
        PanelList _list;
        Vector<float> _heights;  // of the rows as they wrap in this frame
        char _query[kMaxPanelQueryLength + 1] = {};
        bool _openRequested = false;
        bool _focusQuery = false;
    };

}  // namespace BECore
