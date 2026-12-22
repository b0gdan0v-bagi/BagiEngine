#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/MipChain.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <Common/CookedPicture.h>
#include <Common/EngineEnvironment.h>
#include <Common/TempPath.h>
#include <Common/Wait.h>
#include <CoreSDL/SDLScreenshot.h>
#include <CoreSdlGpu/SdlGpuTextureLoader.h>
#include <SdlGpu/SdlGpuTestSupport.h>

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

        class SdlGpuTextureFileTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }
        };

        // The backend as the active renderer, which is what picks its loader
        class ActiveRenderer {
        public:
            explicit ActiveRenderer(SdlGpuRendererBackend& backend) {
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

        PixelBuffer DrawAndRead(SdlGpuRendererBackend& backend, ITexture& texture) {
            Optional<CaptureResult> answer;
            backend.BeginFrame(kBackground);
            backend.DrawTexture(texture, nullptr, 0.0f, 0.0f, static_cast<float>(kSide), static_cast<float>(kSide));
            backend.RequestCapture([&answer](CaptureResult result) { answer = std::move(result); });
            backend.Present();
            if (!answer || !*answer) {
                ADD_FAILURE() << "no capture of the frame";
                return {};
            }
            return std::move(**answer);
        }

    }  // namespace

    TEST_F(SdlGpuTextureFileTest, AFileLoadedThroughTheResourceManagerIsDrawnAndHasTheMipsItsFileAsksFor) {
        ForEachSdlGpuBackend(kSide, kSide, [](SdlGpuRendererBackend& backend, SdlGpuDriver) {
            const ActiveRenderer active(backend);
            const TestTempFolder folder("sdl_gpu_texture");
            const String whole = WritePng(folder, "whole.png");
            const String flat = WritePng(folder, "flat.png");
            SpriteEntry optOut;
            optOut.name = "SdlGpuTextureOptOut"_intern;
            optOut.texturePath = PoolString::Intern(flat);
            optOut.mipmaps = false;
            CoreManager::GetTextureLibrary().AddOrUpdate(optOut);
            ResourceManager& resources = CoreManager::GetResourceManager();
            {
                const ResourceHandle<ITexture> texture = resources.Load<ITexture>(whole.c_str());
                const ResourceHandle<ITexture> single = resources.Load<ITexture>(flat.c_str());
                ASSERT_TRUE(texture);
                ASSERT_TRUE(single);
                EXPECT_EQ(texture->GetState(), ResourceState::Loaded);
                EXPECT_EQ(texture->GetPath(), PoolString::Intern(whole));
                EXPECT_FLOAT_EQ(texture->GetWidth(), static_cast<float>(kTextureWidth));
                EXPECT_FLOAT_EQ(texture->GetHeight(), static_cast<float>(kTextureHeight));
                EXPECT_EQ(texture->GetMipLevelCount(), kLevels);
                EXPECT_EQ(single->GetMipLevelCount(), 1u);
                ExpectPixel(DrawAndRead(backend, *texture), kSide / 2, kSide / 2, kRed);
            }
            CoreManager::GetTextureLibrary().Remove(optOut.name);
            resources.Evict(whole.c_str());
            resources.Evict(flat.c_str());
        });
    }

    TEST_F(SdlGpuTextureFileTest, ARequestedFileIsUploadedByUpdateWithItsMipsAndDrawn) {
        ForEachSdlGpuBackend(kSide, kSide, [](SdlGpuRendererBackend& backend, SdlGpuDriver) {
            const ActiveRenderer active(backend);
            const TestTempFolder folder("sdl_gpu_requested_texture");
            const String path = WritePng(folder, "requested.png");
            ResourceManager& resources = CoreManager::GetResourceManager();
            {
                const AsyncHandle<ITexture> handle = resources.Request<ITexture>(path.c_str());
                ASSERT_TRUE(WaitUntil([&resources] {
                    resources.Update();
                    return resources.GetPendingCount() == 0;
                }));
                ASSERT_TRUE(handle.IsReady());
                EXPECT_EQ(handle.Get()->GetMipLevelCount(), kLevels);
                ExpectPixel(DrawAndRead(backend, *handle.Get()), kSide / 2, kSide / 2, kRed);
            }
            resources.Evict(path.c_str());
        });
    }

    TEST_F(SdlGpuTextureFileTest, TheBlocksOfACookedPictureDrawAsThePictureInEveryFormatOfTheDevice) {
        ForEachSdlGpuBackend(kBlockFrameSide, kBlockFrameSide, [](SdlGpuRendererBackend& backend, SdlGpuDriver) {
            const auto samples = [&backend](TextureBlockFormat format) { return backend.SamplesBlockFormat(format); };
            const auto upload = [&backend](PoolString path, const TextureImage& image) {
                if (const BlockImage* blocks = std::get_if<BlockImage>(&image)) {
                    return backend.CreateFileTexture(path, *blocks);
                }
                const RgbaLevels& rgba = std::get<RgbaLevels>(image);
                return backend.CreateFileTexture(path, rgba.image.pixels.data(), rgba.chain);
            };
            const auto draw = [&backend](ITexture& texture, float side) {
                Optional<CaptureResult> answer;
                backend.BeginFrame(kBackground);
                backend.DrawTexture(texture, nullptr, 0.0f, 0.0f, side, side);
                backend.RequestCapture([&answer](CaptureResult result) { answer = std::move(result); });
                backend.Present();
                return answer && *answer ? std::move(**answer) : PixelBuffer{};
            };
            ExpectBlockFormatsDraw({backend, samples, upload, draw});
        });
    }

    TEST_F(SdlGpuTextureFileTest, ACookedFileIsLoadedAsBlocksOfThePreferredFormat) {
        ForEachSdlGpuBackend(kSide, kSide, [](SdlGpuRendererBackend& backend, SdlGpuDriver) {
            const ActiveRenderer active(backend);
            const TestTempFolder folder("sdl_gpu_cooked_texture");
            const String path = WriteCookedPicture(folder, "cooked.png", MakeCookPicture(kBlockFrameSide, kBlockFrameSide));
            ASSERT_TRUE(backend.GetSampledBlockFormat().has_value());
            ResourceManager& resources = CoreManager::GetResourceManager();
            {
                const ResourceHandle<ITexture> texture = resources.Load<ITexture>(path.c_str());
                ASSERT_TRUE(texture);
                ASSERT_EQ(texture->GetState(), ResourceState::Loaded);
                const uint32_t levels = texture->GetMipLevelCount();
                EXPECT_EQ(texture->GetMemoryUsage(), BlockImage::ChainBytes(kBlockFrameSide, kBlockFrameSide, levels));
                static_cast<void>(DrawAndRead(backend, *texture));
            }
            resources.Evict(path.c_str());
        });
    }

    TEST_F(SdlGpuTextureFileTest, AReloadedFileIsDrawnByTheSameHandle) {
        ForEachSdlGpuBackend(kSide, kSide, [](SdlGpuRendererBackend& backend, SdlGpuDriver) {
            const ActiveRenderer active(backend);
            const TestTempFolder folder("sdl_gpu_reloaded_texture");
            const String path = WritePng(folder, "picture.png");
            const String broken = folder.Write("broken.png", "not a picture");
            // A manager of its own: its textures go before the backend does
            ResourceManager resources;
            resources.RegisterLoader(New<SdlGpuTextureLoader>());
            const ResourceHandle<ITexture> texture = resources.Load<ITexture>(path.c_str());
            const ResourceHandle<ITexture> failed = resources.Load<ITexture>(broken.c_str());
            ASSERT_TRUE(texture);
            ASSERT_TRUE(failed);
            ASSERT_EQ(failed->GetState(), ResourceState::Failed);
            ExpectPixel(DrawAndRead(backend, *texture), kSide / 2, kSide / 2, kRed);

            WritePng(folder, "picture.png", kGreen, kNewSide, kNewSide);
            WritePng(folder, "broken.png", kGreen, kNewSide, kNewSide);
            ASSERT_TRUE(resources.ReloadTexture(PoolString::Intern(path)).value_or(false));
            ASSERT_TRUE(resources.ReloadTexture(PoolString::Intern(broken)).value_or(false));
            resources.Update();

            EXPECT_FLOAT_EQ(texture->GetWidth(), static_cast<float>(kNewSide));
            EXPECT_EQ(texture->GetMipLevelCount(), kNewLevels);
            ExpectPixel(DrawAndRead(backend, *texture), kSide / 2, kSide / 2, kGreen);
            EXPECT_EQ(failed->GetState(), ResourceState::Loaded);
            ExpectPixel(DrawAndRead(backend, *failed), kSide / 2, kSide / 2, kGreen);
        });
    }

    TEST_F(SdlGpuTextureFileTest, AMissingFileIsAFailedTextureThatDrawsNothing) {
        ForEachSdlGpuBackend(kSide, kSide, [](SdlGpuRendererBackend& backend, SdlGpuDriver) {
            const ActiveRenderer active(backend);
            const TestTempFolder folder("sdl_gpu_missing_texture");
            const String missing = folder.PathOf("missing.png");
            ResourceManager& resources = CoreManager::GetResourceManager();
            {
                const ResourceHandle<ITexture> texture = resources.Load<ITexture>(missing.c_str());
                ASSERT_TRUE(texture);
                EXPECT_EQ(texture->GetState(), ResourceState::Failed);
                EXPECT_EQ(texture->GetNativeHandle(), nullptr);
                EXPECT_EQ(texture->GetMemoryUsage(), 0u);
                backend.TakeRenderCounters();
                ExpectPixel(DrawAndRead(backend, *texture), kSide / 2, kSide / 2, kBackground);
                EXPECT_EQ(backend.TakeRenderCounters().drawCalls, 0u);
            }
            resources.Evict(missing.c_str());
        });
    }

}  // namespace BECore::Tests
