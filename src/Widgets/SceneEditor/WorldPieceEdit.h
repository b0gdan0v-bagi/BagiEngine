#pragma once

#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <expected>

namespace BECore {

    class SceneEditHistory;
    class SceneNode;
    class WorldStreamingComponent;

    /**
     * @brief Opens the piece of this index of @p world for editing (`Scene/Streaming/CLAUDE.md`, "Opened pieces"): an authored instance of its node
     * file under the world's node, at the piece's place, as one step of @p history
     *
     * @return the instance, which the scene holds; else why nothing was added: no such piece, one that is open, a node file that cannot be loaded
     */
    [[nodiscard]] std::expected<SceneNode*, String> OpenWorldPiece(SceneEditHistory& history, const WorldStreamingComponent& world, size_t piece, NodeFileLoaderRef loader);

    /// Removes the opened instance of the piece as one step of @p history; false when the piece is not open
    bool CloseWorldPiece(SceneEditHistory& history, const WorldStreamingComponent& world, size_t piece);

    /// The piece that is not open and whose edge is nearest to what the editor shows: the 3D camera, without one the middle of the scene's view
    [[nodiscard]] Optional<size_t> FindNearestClosedPiece(const WorldStreamingComponent& world);

}  // namespace BECore
