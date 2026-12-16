#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/PanelAssets/PanelSlots.h>

namespace BECore {

    /**
     * @brief The slot `mcpConnectFocus` of `McpConnectPanel.xml` (ImGui): draws nothing, and brings the Console window to the front once when asked.
     *
     * The model has no ImGui, and the Console that "Show calls" just opened is a window of its own.
     */
    class McpConnectSlots {
    public:
        /// Registers the slot in the global `PanelSlots`; the handle ends with this object
        void Register();

        /// Brings the Console window to the front in the next draw of the slot
        void RequestConsoleFocus() {
            _focusConsole = true;
        }

    private:
        PanelSlotHandle _slot;
        bool _focusConsole = false;
    };

}  // namespace BECore
