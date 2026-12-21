#include "IAppDocument.h"

#include <Generated/IAppDocument.gen.hpp>

namespace BECore {

    bool IAppDocument::IsDirty() const {
        return !GetDocumentName().empty() && !GetHistory().IsAtSavedPoint();
    }

    bool IAppDocument::TakesSteps() const {
        return !GetDocumentName().empty();
    }

}  // namespace BECore
