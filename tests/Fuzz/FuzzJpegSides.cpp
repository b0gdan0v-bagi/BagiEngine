#include <BECore/Renderer/JpegSides.h>
#include <Fuzz/FuzzChecks.h>
#include <Fuzz/FuzzTargets.h>
#include <cstring>

namespace BECore::Fuzz {

    namespace {

        constexpr int kMaxJpegSide = 0xFFFF;

        bool SameSides(const std::expected<JpegSides, String>& a, const std::expected<JpegSides, String>& b) {
            return a && b && a->width == b->width && a->height == b->height;
        }

    }  // namespace

    void FuzzJpegSides(const uint8_t* data, size_t size) {
        const std::expected<JpegSides, String> sides = ReadJpegSides({data, size});
        if (!sides) {
            FUZZ_CHECK(IsTidyMessage(sides.error()));
        } else {
            FUZZ_CHECK(IsJpeg({data, size}));
            FUZZ_CHECK(sides->width >= 0 && sides->width <= kMaxJpegSide);
            FUZZ_CHECK(sides->height >= 0 && sides->height <= kMaxJpegSide);

            // A buffer of exactly the longer size, so a read past what was given is the sanitizer's finding in the first call
            Vector<uint8_t> longer(size * 2);
            std::memcpy(longer.data(), data, size);
            std::memcpy(longer.data() + size, data, size);
            FUZZ_CHECK(SameSides(sides, ReadJpegSides({longer.data(), longer.size()})));
        }

        // Cut copies of their own, for the same reason
        for (const size_t length : {size / 2, size - (size > 0 ? 1 : 0)}) {
            const Vector<uint8_t> start(data, data + length);
            const std::expected<JpegSides, String> cut = ReadJpegSides({start.data(), start.size()});
            FUZZ_CHECK(!cut || SameSides(sides, cut));
        }
    }

}  // namespace BECore::Fuzz
