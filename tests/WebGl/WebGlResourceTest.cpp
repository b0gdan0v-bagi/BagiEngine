#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <Common/EngineEnvironment.h>
#include <Common/GpuPageCases/GpuPageTestBackend.h>
#include <Common/TempPath.h>
#include <CoreSDL/SDLScreenshot.h>
#include <CoreWebGl/WebGlTexture.h>
#include <WebGl/WebGlTestSupport.h>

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

    // A texture let go leaves the context at once, and the rest with their backend
    TEST(WebGlResourceTest, TheTexturesLetGoAndThoseOfADestroyedBackendLeaveTheContext) {
        WithWebGlBackend(kSide, kSide, [](WebGlRendererBackend& backend) {
            const PixelBuffer pixels = SolidImage(kTextureWidth, kTextureHeight, kRed);
            const IntrusivePtr<ITexture> texture = backend.CreateTexture(pixels.rgba.data(), kTextureWidth, kTextureHeight);
            IntrusivePtr<ITexture> dropped = backend.CreateTexture(pixels.rgba.data(), kTextureWidth, kTextureHeight);
            ASSERT_TRUE(texture && dropped);
            const GLuint textureName = static_cast<const WebGlTexture&>(*texture).GetGlTexture();
            const GLuint droppedName = static_cast<const WebGlTexture&>(*dropped).GetGlTexture();
            dropped = {};
            EXPECT_EQ(glIsTexture(droppedName), static_cast<GLboolean>(GL_FALSE));

            backend.Destroy();
            // The second start gets the context object of the first
            ASSERT_TRUE(backend.InitializeOffscreen(kSide, kSide));
            EXPECT_EQ(glIsTexture(textureName), static_cast<GLboolean>(GL_FALSE));
        });
    }

    TEST(WebGlResourceTest, AFileLoadedThroughTheResourceManagerHasItsPixelsAndTheMipsItsFileAsksFor) {
        EngineEnvironment::EnsureCoreServices();
        WithWebGlBackend(kSide, kSide, [](WebGlRendererBackend& backend) {
            const ActiveWebGlRenderer active(backend);
            const TestTempFolder folder("web_gl_texture");
            const std::expected<PngImage, String> png = EncodePng(SolidImage(kTextureWidth, kTextureHeight, kRed), 0);
            ASSERT_TRUE(png) << png.error().c_str();
            const String content(reinterpret_cast<const char*>(png->bytes.data()), png->bytes.size());
            const String whole = folder.Write("whole.png", content);
            const String flat = folder.Write("flat.png", content);
            const String missing = folder.PathOf("missing.png");
            SpriteEntry optOut;
            optOut.name = "WebGlTextureOptOut"_intern;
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
                ExpectPixel(GpuBackend::ReadTextureLevel(backend, *texture, 0), kTextureWidth / 2, kTextureHeight / 2, kRed);

                EXPECT_EQ(absent->GetState(), ResourceState::Failed);
                EXPECT_EQ(absent->GetNativeHandle(), nullptr);
                EXPECT_EQ(absent->GetMemoryUsage(), 0u);
                backend.TakeRenderCounters();
                CaptureFrame(backend, kBackground, [&] { backend.DrawTexture(*absent, nullptr, 0.0f, 0.0f, 4.0f, 4.0f); });
                EXPECT_EQ(backend.TakeRenderCounters().drawCalls, 0u);
            }
            CoreManager::GetTextureLibrary().Remove(optOut.name);
            resources.Evict(whole.c_str());
            resources.Evict(flat.c_str());
            resources.Evict(missing.c_str());
        });
    }

}  // namespace BECore::Tests
