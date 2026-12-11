#include "AgentChatLaunch.h"

#include <Widgets/ArtGen/ArtGenLaunch.h>
#include <Widgets/EditorLayout/EngineTools.h>

namespace BECore {

    Optional<Path> FindAgentChatBridge(const Vector<Path>& configLayers) {
        return FindEngineScript(configLayers, kAgentChatBridgeScript);
    }

    bool LaunchAgentChatBridge(const Path& script, uint16_t port, const Path& log, String& error) {
        return LaunchArtGenBridge(script, port, log, error);
    }

}  // namespace BECore
