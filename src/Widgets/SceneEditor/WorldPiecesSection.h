#pragma once

#include <BECore/Types/Types.h>
#include <cstddef>

namespace BECore {

    class WorldStreamingComponent;

    /// A click of the "Pieces in the scene" section of a world's card
    struct WorldPieceRequest {
        size_t piece = 0;
        bool open = false;  ///< false: close it
    };

    /// Draws that section: every piece with Open or Close, and the nearest one to open. It changes nothing; the caller does what it answers
    [[nodiscard]] Optional<WorldPieceRequest> DrawWorldPieces(const WorldStreamingComponent& world);

}  // namespace BECore
