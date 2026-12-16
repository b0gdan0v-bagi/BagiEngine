#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// A float image read from a Radiance `.hdr` file: linear RGB, row 0 on top
    struct RadianceImage {
        uint32_t width = 0;
        uint32_t height = 0;
        Vector<Vec3> texels;  ///< `width * height`, row by row
    };

    /**
     * @brief Reads a Radiance `.hdr` file (RGBE, `-Y h +X w`, flat or run-length rows) into linear floats
     *
     * Written here because the engine's stb is PNG-only and holds its implementation in one translation unit. The file is the author's
     * source, but the reader still never trusts a declared size: a side above @p maxSide, a size whose rows the rest of the file cannot
     * hold, a run past its row and a truncated row are refused before anything of that size is allocated. The error is a line for a log.
     */
    [[nodiscard]] std::expected<RadianceImage, String> ReadRadianceImage(Span<const uint8_t> file, uint32_t maxSide);

}  // namespace BECore
