#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The chunks of a `.glb` file, as views of its bytes: valid while the bytes are
    struct GlbChunks {
        StringView json;
        Span<const uint8_t> binary;  ///< empty when the file has no BIN chunk
        /// The chunks of an unknown type, each with its header: whoever writes the file again carries them
        Vector<Span<const uint8_t>> others;
    };

    /// Splits a binary glTF 2.0 file, or says why it is not one. The JSON text is not parsed. Bytes after the length of the header are not read.
    [[nodiscard]] std::expected<GlbChunks, String> SplitGlb(Span<const uint8_t> bytes);

    /// The file of @p chunks, each chunk padded to four bytes as glTF asks. The caller keeps the whole under the 32 bits a length has
    [[nodiscard]] Vector<uint8_t> JoinGlb(const GlbChunks& chunks);

}  // namespace BECore
