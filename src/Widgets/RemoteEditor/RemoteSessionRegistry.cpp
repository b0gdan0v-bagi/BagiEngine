#include "RemoteSessionRegistry.h"

#include <Widgets/RemoteEditor/RemoteSession.h>

namespace BECore {

    RemoteSession* RemoteSessionRegistry::GetRemote() const {
        RemoteSession* const session = Get();
        return session != nullptr && session->GetState() != RemoteSessionState::Detached ? session : nullptr;
    }

    bool RemoteSessionRegistry::TakeStartAttach() {
        const bool first = !_startAttachTaken;
        _startAttachTaken = true;
        return first;
    }

}  // namespace BECore
