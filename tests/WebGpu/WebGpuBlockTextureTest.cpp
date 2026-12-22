#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/BlockImage.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/EngineEnvironment.h>
#include <Common/GpuBlockCases.h>
#include <CoreSDL/ImageLoadJob.h>
#include <CoreWebGpu/WebGpuTexture.h>
#include <WebGpu/WebGpuTestSupport.h>
#include <cstring>

namespace BECore::Tests {

    namespace {

        // Where CMakeLists.txt preloads the cooked sample; the flat one has levels smaller than a block
        constexpr const char* kPicture = "/cooked_sample/picture.png";
        constexpr const char* kFlatPicture = "/cooked_sample/flat.png";
        constexpr uint32_t kPictureSide = 64;
        constexpr uint32_t kSide = 32;
        const Color kBackground{10, 20, 30, 255};

        IntrusivePtr<ITexture> Upload(WebGpuRendererBackend& backend, PoolString path, const TextureImage& image) {
            if (const BlockImage* blocks = std::get_if<BlockImage>(&image)) {
                return backend.CreateFileTexture(path, *blocks);
            }
            const RgbaLevels& rgba = std::get<RgbaLevels>(image);
            return backend.CreateFileTexture(path, rgba.image.pixels.data(), rgba.chain);
        }

        PixelBuffer DrawCorner(WebGpuRendererBackend& backend, ITexture& texture, float side) {
            return CaptureFrame(backend, kBackground, [&] { backend.DrawTexture(texture, nullptr, 0.0f, 0.0f, side, side); });
        }

    }  // namespace

    TEST(WebGpuBlockTextureTest, TheBlocksOfACookedPictureDrawAsThePictureInEveryFormatOfTheDevice) {
        EngineEnvironment::EnsureCoreServices();
        WithWebGpuBackend(kBlockFrameSide, kBlockFrameSide, [](WebGpuRendererBackend& backend) {
            const auto samples = [&backend](TextureBlockFormat format) { return backend.SamplesBlockFormat(format); };
            const auto upload = [&backend](PoolString path, const TextureImage& image) { return Upload(backend, path, image); };
            const auto draw = [&backend](ITexture& texture, float side) { return DrawCorner(backend, texture, side); };
            ExpectBlockFormatsDraw({backend, samples, upload, draw}, kPicture, kFlatPicture);
        });
    }

    TEST(WebGpuBlockTextureTest, TheBlocksOfACookedPictureAreTheLevelsOfTheTextureInEveryFormatOfTheDevice) {
        EngineEnvironment::EnsureCoreServices();
        WithWebGpuBackend(kSide, kSide, [](WebGpuRendererBackend& backend) {
            size_t sampled = 0;
            for (const TextureBlockFormat format : EnumUtils<TextureBlockFormat>::Values()) {
                if (!backend.SamplesBlockFormat(format)) {
                    continue;
                }
                ++sampled;
                for (const char* file : {kPicture, kFlatPicture}) {
                    SCOPED_TRACE(::testing::Message() << file << " as " << EnumUtils<TextureBlockFormat>::ToString(format).data());
                    const PoolString path = PoolString::Intern(file);
                    const auto read = ReadTextureImage(path, {TextureMips::Full(), true, format});
                    ASSERT_TRUE(read.has_value() && std::holds_alternative<BlockImage>(*read));
                    const BlockImage& blocks = std::get<BlockImage>(*read);

                    backend.TakeRenderCounters();
                    const IntrusivePtr<ITexture> texture = backend.CreateFileTexture(path, blocks);
                    ASSERT_TRUE(texture);
                    EXPECT_EQ(backend.TakeRenderCounters().textureUploadBytes, blocks.blocks.size());
                    EXPECT_EQ(texture->GetMemoryUsage(), blocks.blocks.size());
                    EXPECT_EQ(texture->GetMipLevelCount(), blocks.levelCount);
                    EXPECT_EQ(texture->GetWidth(), static_cast<float>(blocks.width));
                    for (uint32_t level = 0; level < blocks.levelCount; ++level) {
                        SCOPED_TRACE(level);
                        const uint32_t columns = BlockImage::BlocksAlong(MipChain::LevelSide(blocks.width, level));
                        const uint32_t rows = BlockImage::BlocksAlong(MipChain::LevelSide(blocks.height, level));
                        const Vector<uint8_t> stored =
                            ReadWebGpuLevel(backend, static_cast<const WebGpuTexture&>(*texture).GetTexture(), level, columns * static_cast<uint32_t>(BlockImage::kBlockBytes), rows,
                                            {columns * BlockImage::kBlockSide, rows * BlockImage::kBlockSide, 1});
                        const Span<const uint8_t> wanted = blocks.GetLevel(level);
                        ASSERT_EQ(stored.size(), wanted.size());
                        EXPECT_EQ(std::memcmp(stored.data(), wanted.data(), stored.size()), 0);
                    }
                }
            }
            EXPECT_GT(sampled, 0u) << "the device reports no block format, so nothing was checked";
        });
    }

    TEST(WebGpuBlockTextureTest, ALoadedCookedFileIsABlockTexture) {
        EngineEnvironment::EnsureCoreServices();
        WithWebGpuBackend(kSide, kSide, [](WebGpuRendererBackend& backend) {
            ASSERT_TRUE(backend.GetSampledBlockFormat().has_value());
            const ActiveWebGpuRenderer active(backend);
            ResourceManager& resources = CoreManager::GetResourceManager();
            {
                const ResourceHandle<ITexture> texture = resources.Load<ITexture>(kPicture);
                ASSERT_TRUE(texture);
                ASSERT_EQ(texture->GetState(), ResourceState::Loaded);
                EXPECT_EQ(texture->GetWidth(), static_cast<float>(kPictureSide));
                EXPECT_EQ(texture->GetMemoryUsage(), BlockImage::ChainBytes(kPictureSide, kPictureSide, texture->GetMipLevelCount()));
            }
            resources.Evict(kPicture);
        });
    }

    // The device would report each of them as an error, which the case's backend expects none of
    TEST(WebGpuBlockTextureTest, BlocksThatCannotBeATextureMakeNone) {
        WithWebGpuBackend(kSide, kSide, [](WebGpuRendererBackend& backend) {
            const Optional<TextureBlockFormat> format = backend.GetSampledBlockFormat();
            ASSERT_TRUE(format.has_value());
            const auto make = [&backend, &format](uint32_t width, uint32_t height, uint32_t levels, size_t bytes) {
                return backend.CreateFileTexture(TexturePaths::memory, BlockImage{*format, width, height, levels, Vector<uint8_t>(bytes)});
            };
            backend.TakeRenderCounters();
            EXPECT_FALSE(make(6, 8, 1, BlockImage::ChainBytes(6, 8, 1)));
            EXPECT_FALSE(make(8, 8, 1, BlockImage::ChainBytes(8, 8, 1) - 1));
            EXPECT_FALSE(make(8, 8, 5, BlockImage::ChainBytes(8, 8, 5)));
            EXPECT_EQ(backend.TakeRenderCounters().textureUploadBytes, 0u);
        });
    }

}  // namespace BECore::Tests
