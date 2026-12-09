#include "ActionsLibrary.h"

#include <BECore/GameManager/CoreManager.h>

namespace BECore {

    ActionsLibrary& ActionsLibrary::GetInstance() {
        return CoreManager::GetActionsLibrary();
    }

}  // namespace BECore
