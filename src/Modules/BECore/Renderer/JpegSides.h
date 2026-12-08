#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The sides a JPEG's frame header names, unchecked: either may be 0 or more than anything should allocate
    struct JpegSides {
        int width = 0;
        int height = 0;
    };

    /// Whether @p bytes start as a JPEG does
    [[nodiscard]] bool IsJpeg(Span<const uint8_t> bytes);

    /**
     * @brief The sides of a whole JPEG, read without decoding it, so a caller can refuse them before a decoder allocates by them.
     *
     * The segments are walked up to the end marker, because the decoder fills what a cut file lacks and reports success. Refused: a file that
     * is no JPEG, is cut or damaged, has no frame header or has two. Takes untrusted bytes.
     */
    [[nodiscard]] std::expected<JpegSides, String> ReadJpegSides(Span<const uint8_t> bytes);

}  // namespace BECore
