#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// The `version` of the start line: the format of a piece (Telemetry/CLAUDE.md, "The piece format")
    inline constexpr int kTelemetryFormatVersion = 1;

    CORE_ENUM(TelemetryPieceKind, uint8_t,
              Events,      ///< JSON lines, the start line first
              Attachment,  ///< a block of bytes as Telemetry::Attach took it
              Forget       ///< a request to delete an install's data: one JSON object
    )

    /// A sealed piece. Its address is (stream, index), and its bytes never change once sealed: a retry sends the same ones.
    struct TelemetryPiece {
        TelemetryPieceKind kind = TelemetryPieceKind::Events;
        String stream;
        uint32_t index = 0;
        uint32_t events = 0;  ///< event lines, the start line not counted; 0 for an attachment
        int64_t started = 0;  ///< Unix seconds at which the session of the piece began, the `started` of its start line
        String bytes;
    };

}  // namespace BECore
