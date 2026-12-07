#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The chunks of a `.glb` file, as views of its bytes: valid while the bytes are
    struct GlbChunks {
        StringView json;
        Span<const uint8_t> binary;  ///< empty when the file has no BIN chunk
    };

    /// Splits a binary glTF 2.0 file, or says why it is not one. The JSON text is not parsed. Bytes after the length of the header are not read.
    [[nodiscard]] std::expected<GlbChunks, String> SplitGlb(Span<const uint8_t> bytes);

}  // namespace BECore
