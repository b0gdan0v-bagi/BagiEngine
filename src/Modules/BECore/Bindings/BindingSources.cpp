#include "BindingSources.h"

namespace BECore {

    PanelDataSources& GetBindingSources() {
        static PanelDataSources sources;
        return sources;
    }

}  // namespace BECore
