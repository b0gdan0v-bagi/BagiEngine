#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// The bridge script, relative to the engine checkout
    inline constexpr StringView kArtGenBridgeScript = "tools/artgen/artgen_bridge.py";

    /// The generation service's bridge among the content roots (`FindEngineScript`); nullopt in a packaged build and on the web
    [[nodiscard]] Optional<Path> FindArtGenBridge(const Vector<Path>& configLayers);

    /// The arguments that start the bridge for the editor on @p port, writing its lines to @p log; it exits when that editor goes away.
    /// @p engine, the absolute path of a game executable, judges the models of its runs; empty: none
    [[nodiscard]] Vector<String> BuildBridgeLaunch(StringView python, StringView script, uint16_t port, StringView log, StringView engine = {});

    /**
     * @brief Starts the bridge in the background (no standard streams: an editor started from the desktop has none to hand over), not waited
     * for; its lines go to @p log. False with @p error (from SDL) when the process could not be created.
     */
    bool LaunchArtGenBridge(const Path& script, uint16_t port, const Path& log, String& error, StringView engine = {});

}  // namespace BECore
