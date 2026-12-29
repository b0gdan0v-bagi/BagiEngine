#pragma once

#include <BECore/Renderer/IRenderer.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>
#include <expected>

/// The pictures an order carries, and how a too long order makes them smaller, as `_fitted` of `artgen_order_write.py` does
namespace BECore {

    /// A picture is halved only while its longer side is above this (`MIN_SHRUNK_SIDE`), so that a sketch keeps its shape
    inline constexpr uint32_t kMinArtGenOrderShrunkSide = 256;
    /// `MAX_SIDE` of the Python reader
    inline constexpr uint32_t kMaxArtGenOrderPictureSide = 4096;
    /// How many picture files an ArtGenOrderPictureCache remembers
    inline constexpr size_t kMaxArtGenOrderCachedPictures = 8;
    inline constexpr size_t kNoArtGenOrderBudget = SIZE_MAX;

    /// What a picture file is told by: another time or size is another picture
    struct ArtGenOrderPictureFile {
        String real;  // empty: the picture is of no file and is not remembered
        int64_t modifyTimeNs = 0;
        uint64_t size = 0;
    };

    struct ArtGenOrderPicture {
        String path;            // from the project's folder, with `/`
        Vector<uint8_t> bytes;  // what the order carries; empty while givenUp
        uint32_t width = 0;
        uint32_t height = 0;
        ArtGenOrderPictureFile file{};
        /// The bytes of the file, kept once `bytes` is a halving of them
        Vector<uint8_t> original{};
        /// The picture decoded and halved `decodedHalvings` times; empty until a halving needs it
        PixelBuffer decoded{};
        uint32_t decodedHalvings = 0;
        uint32_t halvings = 0;
        /// The PNG of this halving is longer than the budget and was not finished: it is halved again before any other
        bool givenUp = false;
    };

    /// One halving of a remembered picture: its PNG, or the length it is known to be longer than
    struct ArtGenOrderHalving {
        Vector<uint8_t> bytes;
        size_t longerThan = 0;
    };

    struct ArtGenOrderCachedPicture {
        ArtGenOrderPictureFile file;
        uint32_t width = 0;
        uint32_t height = 0;
        Vector<ArtGenOrderHalving> halvings;  // the first is the half of the file's picture
    };

    /// What the orders written before learnt of their pictures, so that the jobs of a set decode and encode a reference once
    class ArtGenOrderPictureCache {
    public:
        /// Valid until the next Add()
        [[nodiscard]] ArtGenOrderCachedPicture* Find(const ArtGenOrderPictureFile& file);
        /// Replaces what was known of the same path, else drops the oldest entry of a full cache
        void Add(const ArtGenOrderPictureFile& file, uint32_t width, uint32_t height);

        void CountDecode() {
            ++_decodes;
        }

        /// A PNG that was written to its end
        void CountEncode() {
            ++_encodes;
        }

        [[nodiscard]] uint32_t GetDecodes() const {
            return _decodes;
        }

        [[nodiscard]] uint32_t GetEncodes() const {
            return _encodes;
        }

    private:
        Vector<ArtGenOrderCachedPicture> _pictures;  // the oldest first
        uint32_t _decodes = 0;
        uint32_t _encodes = 0;
    };

    /**
     * @brief Halves, with a box filter over 2x2 blocks, the picture of the most bytes among those still above kMinArtGenOrderShrunkSide
     *
     * It is written again as a PNG: opaque and colourless as grey, opaque as RGB. False when no picture is left to halve. A PNG longer
     * than @p maxBytes may be given up (ArtGenOrderPicture::givenUp), never one of a picture that cannot be halved again.
     */
    [[nodiscard]] std::expected<bool, String> HalveLargestArtGenOrderPicture(Vector<ArtGenOrderPicture>& pictures, size_t maxBytes = kNoArtGenOrderBudget, ArtGenOrderPictureCache* cache = nullptr);

    /// Each picture's path, sides and bytes on one line, for the refusal of an order that cannot be made small enough
    [[nodiscard]] String DescribeArtGenOrderPictures(const Vector<ArtGenOrderPicture>& pictures);

}  // namespace BECore
