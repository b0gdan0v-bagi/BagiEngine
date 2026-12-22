#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// The `version` of the start line: the format of a piece (Telemetry/CLAUDE.md, "The piece format")
    inline constexpr int kTelemetryFormatVersion = 1;

    /// A sealed piece. Its address is (stream, index), and its bytes never change once sealed: a retry sends the same ones.
    struct TelemetryPiece {
        String stream;
        uint32_t index = 0;
        uint32_t events = 0;  ///< event lines, the start line not counted
        int64_t started = 0;  ///< Unix seconds at which the session of the piece began, the `started` of its start line
        String bytes;
    };

}  // namespace BECore
