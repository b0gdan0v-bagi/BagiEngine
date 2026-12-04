#pragma once

#include <BECore/Widgets/PanelAssets/PanelDataSources.h>

namespace BECore {

    /**
     * @brief The named objects a bindings document reaches by the name of a level: whoever owns an object registers it here under that name
     *
     * The contract is that of `PanelDataSources` (a provider asked at every use, a handle that unregisters), in a registry of its own, so the names of the editor
     * panels and the names of levels never meet. Main thread only.
     */
    [[nodiscard]] PanelDataSources& GetBindingSources();

}  // namespace BECore
