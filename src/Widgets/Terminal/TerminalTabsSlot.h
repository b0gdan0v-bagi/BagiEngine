#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/PanelAssets/PanelSlots.h>
#include <Widgets/Terminal/TerminalTabs.h>
#include <imgui.h>

namespace BECore {

    /**
     * @brief The slot `terminalTabs` of `TerminalPanel.xml` (ImGui): the tab strip over a `TerminalTabs`, with the "+" and the list of launchers
     *
     * The asset's own tabs are static, so the strip is drawn here. Owned by the panel's model, which registers it in its `Initialize`; the tabs
     * outlive it. The slot only changes the list through `TerminalTabs`, and never destroys a session while it draws (the screen slot draws after it
     * in the same frame): a close is a request that the next `TerminalTabs::Update` settles.
     *
     * - The list follows the bar: a tab the bar shows that is not the active one becomes active (a click, a right click, a close that was asked
     *   for). A change of the active tab made in code is shown with `SetSelected` on the frame it is seen only, and the bar is not followed that
     *   frame, or the bar and the tabs would fight over which is selected. Tabs have `NoAssumedClosure`: a close is a request, so the tab stays.
     * - The label is `<title>###tab<id>` (an ended or failed program says so), so the ImGui id is the tab's whatever the title. It is rebuilt only
     *   when the title or the phase changed, not each frame.
     * - "+" starts a tab of the last choice, "v" lists the launchers (the last choice marked, one whose program was not found disabled with the
     *   reason as its tooltip); both are disabled at `kMaxTerminalTabs`. A choice from the list is remembered through `SetLauncherChoice`.
     * - A double click on a tab and its context menu (Rename, Restart, Show calls, Revert, Close) start the flows the panel's model shows as popups;
     *   the last two run the panel's commands on the active tab, which the right click made the one clicked.
     */
    class TerminalTabsSlot {
    public:
        explicit TerminalTabsSlot(TerminalTabs& tabs) : _tabs(tabs) {}

        /// Registers the slot in the global `PanelSlots`; the handle ends with this object
        void Register();

        /// Brings the Console window to the front in the next draw of the strip: the model has no ImGui, and the Console it just opened is a window of its own
        void RequestConsoleFocus() {
            _focusConsole = true;
        }

    private:
        struct TabLabel {
            TerminalTabId id = 0;
            String title;
            TerminalSessionPhase phase = TerminalSessionPhase::NotStarted;
            String text;
        };

        void DrawStrip();
        void DrawTab(size_t index, bool activeChanged, Optional<TerminalTabId> active);
        void DrawNewTabButtons();
        void DrawLauncherList();
        void AddTab(TerminalLauncherKind kind, bool remember);
        const String& LabelOf(size_t index);

        TerminalTabs& _tabs;
        PanelSlotHandle _slot;
        Optional<TerminalTabId> _shownActive;
        Vector<TabLabel> _labels;
        ImVec2 _listPosition;
        Vector<TerminalLauncherInfo> _launchers;
        bool _focusConsole = false;
    };

}  // namespace BECore
