#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

/// The pictures an order carries, and how a too long order makes them smaller, as `_fitted` of `artgen_order_write.py` does
namespace BECore {

    /// A picture is halved only while its longer side is above this (`MIN_SHRUNK_SIDE`), so that a sketch keeps its shape
    inline constexpr uint32_t kMinArtGenOrderShrunkSide = 256;

    struct ArtGenOrderPicture {
        String path;  // from the project's folder, with `/`
        Vector<uint8_t> bytes;
        uint32_t width = 0;
        uint32_t height = 0;
    };

    /**
     * @brief Halves, with a box filter over 2x2 blocks, the picture of the most bytes among those still above kMinArtGenOrderShrunkSide
     *
     * It is written again as a PNG: opaque and colourless as grey, opaque as RGB. False when no picture is left to halve.
     */
    [[nodiscard]] std::expected<bool, String> HalveLargestArtGenOrderPicture(Vector<ArtGenOrderPicture>& pictures);

    /// Each picture's path, sides and bytes on one line, for the refusal of an order that cannot be made small enough
    [[nodiscard]] String DescribeArtGenOrderPictures(const Vector<ArtGenOrderPicture>& pictures);

}  // namespace BECore
