#include "CursorCapture.h"

#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/FrameDemand.h>

namespace BECore {

    void CursorCapture::Request(bool captured) {
        if (_requested != captured) {
            _requested = captured;
            CoreManager::GetFrameDemand().Request();
        }
    }

    bool CursorCapture::IsInEffect() const {
        return _requested && _granted && _focused && !CoreManager::GetPlaySession().DropsGameInput();
    }

}  // namespace BECore
