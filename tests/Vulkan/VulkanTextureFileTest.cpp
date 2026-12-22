#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/CookedPicture.h>
#include <Common/TempPath.h>
#include <Common/Wait.h>
#include <CoreSDL/SDLScreenshot.h>
#include <CoreVulkan/VulkanTextureLoader.h>
#include <CoreVulkan/VulkanTextureUpload.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 32;
        constexpr uint32_t kTextureWidth = 8;
        constexpr uint32_t kTextureHeight = 4;
        constexpr uint32_t kLevels = 4;
        const Color kBackground{10, 20, 30, 255};
        const Color kRed{255, 0, 0, 255};
        const Color kGreen{0, 255, 0, 255};
        constexpr uint32_t kNewSide = 4;
        constexpr uint32_t kNewLevels = 3;

        // The backend as the active renderer, which is what its loader asks for
        class ActiveRenderer {
        public:
            explicit ActiveRenderer(VulkanRendererBackend& backend) {
                CoreManager::GetRendererManager().SetRenderer(IntrusivePtr<IRenderer>(&backend));
            }
            ~ActiveRenderer() {
                CoreManager::GetRendererManager().SetRenderer({});
            }
            ActiveRenderer(const ActiveRenderer&) = delete;
            ActiveRenderer& operator=(const ActiveRenderer&) = delete;
        };

        String WritePng(const TestTempFolder& folder, const char* name, const Color& color = kRed, uint32_t width = kTextureWidth, uint32_t height = kTextureHeight) {
            PixelBuffer image;
            image.width = width;
            image.height = height;
            for (uint32_t pixel = 0; pixel < width * height; ++pixel) {
                image.rgba.insert(image.rgba.end(), {color.r, color.g, color.b, color.a});
            }
            const std::expected<PngImage, String> png = EncodePng(image, 0);
            if (!png) {
                ADD_FAILURE() << png.error().c_str();
                return {};
            }
            return folder.Write(name, String(reinterpret_cast<const char*>(png->bytes.data()), png->bytes.size()));
        }

    }  // namespace

    TEST(VulkanTextureFileTest, ARequestedFileIsUploadedByUpdateWithItsMipsAndDrawn) {
        ForEachOffscreenBackend(kSide, kSide, [](VulkanRendererBackend& backend) {
            const ActiveRenderer active(backend);
            const TestTempFolder folder("vulkan_requested_texture");
            const String path = WritePng(folder, "requested.png");
            // A manager of its own: its textures go before the backend does
            ResourceManager resources;
            resources.RegisterLoader(New<VulkanTextureLoader>());

            const AsyncHandle<ITexture> handle = resources.Request<ITexture>(path.c_str());
            ASSERT_TRUE(WaitUntil([&resources] {
                resources.Update();
                return resources.GetPendingCount() == 0;
            }));

            ASSERT_TRUE(handle.IsReady());
            ITexture& texture = *handle.Get();
            EXPECT_EQ(texture.GetMipLevelCount(), kLevels);
            const PixelBuffer frame =
                CaptureFrame(backend, kBackground, [&backend, &texture] { backend.DrawTexture(texture, nullptr, 0.0f, 0.0f, static_cast<float>(kSide), static_cast<float>(kSide)); });
            ExpectPixel(frame, kSide / 2, kSide / 2, kRed);
        });
    }

    TEST(VulkanTextureFileTest, AReloadedFileIsDrawnByTheSameHandle) {
        ForEachOffscreenBackend(kSide, kSide, [](VulkanRendererBackend& backend) {
            const ActiveRenderer active(backend);
            const TestTempFolder folder("vulkan_reloaded_texture");
            const String path = WritePng(folder, "picture.png");
            const String broken = folder.Write("broken.png", "not a picture");
            ResourceManager resources;
            resources.RegisterLoader(New<VulkanTextureLoader>());
            const ResourceHandle<ITexture> texture = resources.Load<ITexture>(path.c_str());
            const ResourceHandle<ITexture> failed = resources.Load<ITexture>(broken.c_str());
            ASSERT_TRUE(texture);
            ASSERT_TRUE(failed);
            ASSERT_EQ(failed->GetState(), ResourceState::Failed);
            const auto draw = [&backend](ITexture& drawn) {
                return CaptureFrame(backend, kBackground, [&backend, &drawn] { backend.DrawTexture(drawn, nullptr, 0.0f, 0.0f, static_cast<float>(kSide), static_cast<float>(kSide)); });
            };
            ExpectPixel(draw(*texture), kSide / 2, kSide / 2, kRed);

            WritePng(folder, "picture.png", kGreen, kNewSide, kNewSide);
            WritePng(folder, "broken.png", kGreen, kNewSide, kNewSide);
            ASSERT_TRUE(resources.ReloadTexture(PoolString::Intern(path)).value_or(false));
            ASSERT_TRUE(resources.ReloadTexture(PoolString::Intern(broken)).value_or(false));
            resources.Update();

            EXPECT_FLOAT_EQ(texture->GetWidth(), static_cast<float>(kNewSide));
            EXPECT_EQ(texture->GetMipLevelCount(), kNewLevels);
            ExpectPixel(draw(*texture), kSide / 2, kSide / 2, kGreen);
            EXPECT_EQ(failed->GetState(), ResourceState::Loaded);
            ExpectPixel(draw(*failed), kSide / 2, kSide / 2, kGreen);
        });
    }

    TEST(VulkanTextureFileTest, TheBlocksOfACookedPictureDrawAsThePictureInEveryFormatOfTheDevice) {
        ForEachOffscreenBackend(kBlockFrameSide, kBlockFrameSide, [](VulkanRendererBackend& backend) {
            const auto samples = [&backend](TextureBlockFormat format) { return backend.SamplesBlockFormat(format); };
            const auto upload = [&backend](PoolString path, const TextureImage& image) -> IntrusivePtr<ITexture> {
                if (const BlockImage* blocks = std::get_if<BlockImage>(&image)) {
                    return VulkanTextureUpload::Upload(backend, path, *blocks);
                }
                const RgbaLevels& rgba = std::get<RgbaLevels>(image);
                return VulkanTextureUpload::Upload(backend, path, rgba.image.pixels.data(), rgba.chain, TexelContent::Color);
            };
            const auto draw = [&backend](ITexture& texture, float side) {
                return CaptureFrame(backend, kBackground, [&backend, &texture, side] { backend.DrawTexture(texture, nullptr, 0.0f, 0.0f, side, side); });
            };
            ExpectBlockFormatsDraw({backend, samples, upload, draw});
        });
    }

    TEST(VulkanTextureFileTest, ACookedFileIsLoadedAsBlocksOfThePreferredFormat) {
        ForEachOffscreenBackend(kSide, kSide, [](VulkanRendererBackend& backend) {
            const ActiveRenderer active(backend);
            const TestTempFolder folder("vulkan_cooked_texture");
            const String path = WriteCookedPicture(folder, "cooked.png", MakeCookPicture(kBlockFrameSide, kBlockFrameSide));
            ASSERT_TRUE(backend.GetSampledBlockFormat().has_value());
            ResourceManager resources;
            resources.RegisterLoader(New<VulkanTextureLoader>());

            const ResourceHandle<ITexture> texture = resources.Load<ITexture>(path.c_str());

            ASSERT_TRUE(texture);
            ASSERT_EQ(texture->GetState(), ResourceState::Loaded);
            const uint32_t levels = texture->GetMipLevelCount();
            EXPECT_EQ(texture->GetMemoryUsage(), BlockImage::ChainBytes(kBlockFrameSide, kBlockFrameSide, levels));
            static_cast<void>(CaptureFrame(backend, kBackground, [&backend, &texture] { backend.DrawTexture(*texture, nullptr, 0.0f, 0.0f, static_cast<float>(kSide), static_cast<float>(kSide)); }));
        });
    }

}  // namespace BECore::Tests
