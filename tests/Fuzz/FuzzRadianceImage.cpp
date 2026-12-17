#include <BECore/Renderer/Environment/RadianceImage.h>
#include <Fuzz/FuzzChecks.h>
#include <Fuzz/FuzzTargets.h>
#include <cmath>

namespace BECore::Fuzz {

    namespace {

        /// The side the target allows: a file of the largest input holds at most a few hundred rows of it, so one input stays cheap
        constexpr uint32_t kMaxSide = 256;

        bool Finite(const Vec3& texel) {
            return std::isfinite(texel.x) && std::isfinite(texel.y) && std::isfinite(texel.z) && texel.x >= 0.0f && texel.y >= 0.0f && texel.z >= 0.0f;
        }

    }  // namespace

    void FuzzRadianceImage(const uint8_t* data, size_t size) {
        // A buffer of exactly the input's size, so a read past it is the sanitizer's finding
        const Vector<uint8_t> file(data, data + size);
        const std::expected<RadianceImage, String> image = ReadRadianceImage({file.data(), file.size()}, kMaxSide);
        if (!image) {
            FUZZ_CHECK(IsTidyMessage(image.error()));
            return;
        }
        FUZZ_CHECK(image->width >= 1 && image->width <= kMaxSide && image->height >= 1 && image->height <= kMaxSide);
        FUZZ_CHECK(image->texels.size() == static_cast<size_t>(image->width) * image->height);
        for (const Vec3& texel : image->texels) {
            FUZZ_CHECK(Finite(texel));
        }

        // The limit is only a limit: the longest side as the limit reads the same image, one less refuses it
        const uint32_t longest = std::max(image->width, image->height);
        const std::expected<RadianceImage, String> tight = ReadRadianceImage({file.data(), file.size()}, longest);
        FUZZ_CHECK(tight && tight->width == image->width && tight->height == image->height && tight->texels == image->texels);
        const std::expected<RadianceImage, String> tighter = ReadRadianceImage({file.data(), file.size()}, longest - 1);
        FUZZ_CHECK(!tighter && IsTidyMessage(tighter.error()));
    }

}  // namespace BECore::Fuzz
