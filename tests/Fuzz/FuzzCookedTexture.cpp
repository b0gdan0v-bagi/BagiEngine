#include <BECore/Renderer/BlockImage.h>
#include <BECore/Renderer/MipChain.h>
#include <BECore/Utils/EnumUtils.h>
#include <CoreSDL/CookedTexture.h>
#include <Fuzz/FuzzChecks.h>
#include <Fuzz/FuzzTargets.h>

namespace BECore::Fuzz {

    namespace {

        /// Every read of an opened file: a level count within what the file and the size allow, and buffers of exactly those levels
        void ReadLevels(const CookedTexture& texture, TextureMips mips) {
            const uint32_t width = texture.GetWidth();
            const uint32_t height = texture.GetHeight();
            const uint32_t levels = std::min(MipChain::CountLevels(width, height, mips), texture.GetLevelCount());

            for (const TextureBlockFormat format : EnumUtils<TextureBlockFormat>::Values()) {
                const std::expected<BlockImage, String> blocks = texture.ReadBlocks(format, mips);
                if (!blocks) {
                    FUZZ_CHECK(IsTidyMessage(blocks.error()));
                    continue;
                }
                FUZZ_CHECK(blocks->format == format && blocks->width == width && blocks->height == height);
                FUZZ_CHECK(blocks->levelCount == levels);
                FUZZ_CHECK(blocks->blocks.size() == BlockImage::ChainBytes(width, height, levels));
            }

            const std::expected<CookedRgba, String> rgba = texture.ReadRgba(mips);
            if (!rgba) {
                FUZZ_CHECK(IsTidyMessage(rgba.error()));
                return;
            }
            FUZZ_CHECK(rgba->image.width == width && rgba->image.height == height);
            FUZZ_CHECK(rgba->levelCount == levels);
            FUZZ_CHECK(rgba->image.pixels.size() == MipChain::ChainBytes(width, height, 1));
            FUZZ_CHECK(rgba->image.pixels.size() + rgba->mipPixels.size() == MipChain::ChainBytes(width, height, levels));
        }

    }  // namespace

    void FuzzCookedTexture(const uint8_t* data, size_t size) {
        // Buffers of exactly the input's size, so a read past it is the sanitizer's finding
        Vector<uint8_t> file(data, data + size);
        const bool hasKey = HasCookedSourceKey({file.data(), file.size()});

        // The writer's last step over any bytes: it finds the place of the digest or refuses, and a sealed file seals to itself
        Vector<uint8_t> sealed = file;
        if (SealCookedTexture({sealed.data(), sealed.size()})) {
            Vector<uint8_t> again = sealed;
            FUZZ_CHECK(SealCookedTexture({again.data(), again.size()}).has_value());
            FUZZ_CHECK(again == sealed);

            // The digest is no signature: a sealed file of any bytes gets past it, and is refused or opened
            const std::expected<CookedTexture, String> resealed = CookedTexture::Open(std::move(again));
            if (!resealed) {
                FUZZ_CHECK(IsTidyMessage(resealed.error()));
            }
        }

        // Levels are read only of the file as it is: the transcoder asserts on damaged blocks, and the digest is what keeps them from it
        const std::expected<CookedTexture, String> texture = CookedTexture::Open(std::move(file));
        if (!texture) {
            FUZZ_CHECK(IsTidyMessage(texture.error()));
            return;
        }
        FUZZ_CHECK(hasKey);
        FUZZ_CHECK(texture->GetWidth() > 0 && texture->GetHeight() > 0 && texture->GetLevelCount() > 0);
        FUZZ_CHECK(texture->GetSourceKey().size() < size);

        ReadLevels(*texture, TextureMips::Full());
        ReadLevels(*texture, TextureMips::None());
    }

}  // namespace BECore::Fuzz
