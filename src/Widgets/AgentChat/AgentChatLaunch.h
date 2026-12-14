#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// The sidecar's script, relative to the engine checkout
    inline constexpr StringView kAgentChatBridgeScript = "tools/agentchat/agentchat_bridge.py";

    /// The sidecar among the content roots (`FindEngineScript`); nullopt in a packaged build and on the web
    [[nodiscard]] Optional<Path> FindAgentChatBridge(const Vector<Path>& configLayers);

    /**
     * @brief Starts the sidecar in the background for the control API on @p port (`--exit-with-editor`, its lines to @p log), not waited for.
     * False with @p error when the process could not be created. The process is made the way the art service's bridge is (`LaunchArtGenBridge`: the
     * starter takes any script of the engine and its arguments are the same).
     */
    bool LaunchAgentChatBridge(const Path& script, uint16_t port, const Path& log, String& error);

}  // namespace BECore
