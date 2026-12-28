#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <Common/EngineEnvironment.h>
#include <Common/GpuPageCases/GpuPageTestBackend.h>
#include <Common/TempPath.h>
#include <CoreSDL/SDLScreenshot.h>
#include <WebGpu/WebGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 32;
        constexpr uint32_t kTextureWidth = 8;
        constexpr uint32_t kTextureHeight = 4;
        constexpr uint32_t kLevels = 4;
        const Color kBackground{10, 20, 30, 255};
        const Color kRed{255, 0, 0, 255};

        PixelBuffer SolidImage(uint32_t width, uint32_t height, const Color& colour) {
            PixelBuffer image;
            image.width = width;
            image.height = height;
            for (uint32_t pixel = 0; pixel < width * height; ++pixel) {
                image.rgba.insert(image.rgba.end(), {colour.r, colour.g, colour.b, colour.a});
            }
            return image;
        }

    }  // namespace

    // A destroyed texture fails the whole submit that names it: the frame's commands, which name the target, are not submitted yet when its
    // last holder lets it go
    TEST(WebGpuResourceTest, AResourceReleasedInTheFrameThatDrewIntoItFailsNothing) {
        WithWebGpuBackend(kSide, kSide, [](WebGpuRendererBackend& backend) {
            IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kTextureWidth, kTextureHeight);
            ASSERT_TRUE(target);
            const PixelBuffer back = CaptureFrame(backend, kBackground, [&] {
                backend.SetRenderTarget(target.Get());
                backend.UnsetRenderTarget();
                target = {};
            });
            ExpectPixel(back, 0, 0, kBackground);
        });
    }

    TEST(WebGpuResourceTest, AFileLoadedThroughTheResourceManagerHasItsPixelsAndTheMipsItsFileAsksFor) {
        EngineEnvironment::EnsureCoreServices();
        WithWebGpuBackend(kSide, kSide, [](WebGpuRendererBackend& backend) {
            const ActiveWebGpuRenderer active(backend);
            const TestTempFolder folder("web_gpu_texture");
            const std::expected<PngImage, String> png = EncodePng(SolidImage(kTextureWidth, kTextureHeight, kRed), 0);
            ASSERT_TRUE(png) << png.error().c_str();
            const String content(reinterpret_cast<const char*>(png->bytes.data()), png->bytes.size());
            const String whole = folder.Write("whole.png", content);
            const String flat = folder.Write("flat.png", content);
            const String missing = folder.PathOf("missing.png");
            SpriteEntry optOut;
            optOut.name = "WebGpuTextureOptOut"_intern;
            optOut.texturePath = PoolString::Intern(flat);
            optOut.mipmaps = false;
            CoreManager::GetTextureLibrary().AddOrUpdate(optOut);
            ResourceManager& resources = CoreManager::GetResourceManager();
            {
                const ResourceHandle<ITexture> texture = resources.Load<ITexture>(whole.c_str());
                const ResourceHandle<ITexture> single = resources.Load<ITexture>(flat.c_str());
                const ResourceHandle<ITexture> absent = resources.Load<ITexture>(missing.c_str());
                ASSERT_TRUE(texture && single && absent);
                EXPECT_EQ(texture->GetState(), ResourceState::Loaded);
                EXPECT_EQ(texture->GetPath(), PoolString::Intern(whole));
                EXPECT_FLOAT_EQ(texture->GetWidth(), static_cast<float>(kTextureWidth));
                EXPECT_FLOAT_EQ(texture->GetHeight(), static_cast<float>(kTextureHeight));
                EXPECT_EQ(texture->GetMipLevelCount(), kLevels);
                EXPECT_EQ(single->GetMipLevelCount(), 1u);
                ExpectPixel(GpuBackend::ReadTextureLevel(backend, *texture.Get(), 0), kTextureWidth / 2, kTextureHeight / 2, kRed);

                EXPECT_EQ(absent->GetState(), ResourceState::Failed);
                EXPECT_EQ(absent->GetNativeHandle(), nullptr);
                EXPECT_EQ(absent->GetMemoryUsage(), 0u);
                backend.TakeRenderCounters();
                const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                    backend.DrawTexture(*absent, nullptr, 0.0f, 0.0f, 4.0f, 4.0f);
                    backend.DrawTexture(*texture.Get(), nullptr, 8.0f, 8.0f, 4.0f, 4.0f);
                });
                EXPECT_EQ(backend.TakeRenderCounters().drawCalls, 1u) << "the loaded texture alone is drawn";
                ExpectPixel(image, 2, 2, kBackground);
                ExpectPixel(image, 10, 10, kRed);
            }
            CoreManager::GetTextureLibrary().Remove(optOut.name);
            resources.Evict(whole.c_str());
            resources.Evict(flat.c_str());
            resources.Evict(missing.c_str());
        });
    }

}  // namespace BECore::Tests
