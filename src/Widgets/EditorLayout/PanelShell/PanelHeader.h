#pragma once

#include <BECore/PoolString/PoolString.h>

namespace BECore {

    class PanelShellModel;

    /**
     * @brief The buttons of a panel's header: one for each other place and, while the panel is not pinned, a pin. Closing is ImGui's own button
     *
     * At the end of the tab bar for a docked panel that is seen, in the title bar for a window of its own; nothing for a window that is no panel of
     * PanelCatalog. A press emits the command of the place or of the pin with the panel's id, so a person and an agent take one path. ImGui calls: between
     * the Begin and the End of the panel's window.
     */
    class PanelHeader {
    public:
        static void Draw(const PanelShellModel& model, PoolString panel);
    };

}  // namespace BECore
