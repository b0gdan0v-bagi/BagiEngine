#include "IAppDocument.h"

#include <Generated/IAppDocument.gen.hpp>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>

namespace BECore {

    bool IAppDocument::IsDirty() const {
        return !GetDocumentName().empty() && !GetHistory().IsAtSavedPoint();
    }

    bool IAppDocument::TakesSteps() const {
        // With a program attached the editor shows it, and nothing local is edited
        return !GetDocumentName().empty() && RemoteSessionRegistry::GetInstance().GetRemote() == nullptr;
    }

}  // namespace BECore
