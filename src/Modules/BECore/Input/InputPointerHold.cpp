#include "InputPointerHold.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputMap.h>

namespace BECore {

    void InputPointerHold::Begin(uint32_t which) {
        _which = which;
        _releaseCount = CoreManager::GetInputMap().GetPointerReleaseCount();
    }

    bool InputPointerHold::End(uint32_t which) {
        return _which == which && Release();
    }

    bool InputPointerHold::Release() {
        if (!_which) {
            return false;
        }
        const uint32_t which = *_which;
        _which.reset();
        InputMap& map = CoreManager::GetInputMap();
        if (map.GetPointerReleaseCount() == _releaseCount) {
            map.ReleasePointer(which);
        }
        return true;
    }

}  // namespace BECore
