#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/MipChain.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <Common/EngineEnvironment.h>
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
        constexpr uint32_t kBeyondAnyDevice = 1u << 30;
        const Color kBackground{10, 20, 30, 255};
        const Color kRed{255, 0, 0, 255};
        const Color kGreen{0, 200, 40, 255};
        const Color kBlack{0, 0, 0, 255};

        // The backend as the active renderer, which is what picks its loader
        class ActiveRenderer {
        public:
            explicit ActiveRenderer(WebGlRendererBackend& backend) {
                CoreManager::GetRendererManager().SetRenderer(IntrusivePtr<IRenderer>(&backend));
            }
            ~ActiveRenderer() {
                CoreManager::GetRendererManager().SetRenderer({});
            }
            ActiveRenderer(const ActiveRenderer&) = delete;
            ActiveRenderer& operator=(const ActiveRenderer&) = delete;
        };

        PixelBuffer SolidImage(uint32_t width, uint32_t height, const Color& colour) {
            PixelBuffer image;
            image.width = width;
            image.height = height;
            for (uint32_t pixel = 0; pixel < width * height; ++pixel) {
                image.rgba.insert(image.rgba.end(), {colour.r, colour.g, colour.b, colour.a});
            }
            return image;
        }

        // A level of @p texture as its bytes are stored
        PixelBuffer ReadTexture(const ITexture& texture, uint32_t level) {
            const auto name = static_cast<const WebGlTexture&>(texture).GetGlTexture();
            const uint32_t width = MipChain::LevelSide(static_cast<uint32_t>(texture.GetWidth()), level);
            const uint32_t height = MipChain::LevelSide(static_cast<uint32_t>(texture.GetHeight()), level);
            GLuint framebuffer = 0;
            glGenFramebuffers(1, &framebuffer);
            glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, name, static_cast<GLint>(level));
            PixelBuffer image = ReadBoundFramebuffer(width, height);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glDeleteFramebuffers(1, &framebuffer);
            return image;
        }

    }  // namespace

    TEST(WebGlResourceTest, ATextureKeepsItsPixelsGetsItsMipLevelsAndCountsThem) {
        WithWebGlBackend(kSide, kSide, [](WebGlRendererBackend& backend) {
            constexpr uint32_t kWidth = 6;
            constexpr uint32_t kHeight = 4;
            // The upper half red, the lower green: a turned upload shows
            PixelBuffer pixels = SolidImage(kWidth, kHeight / 2, kRed);
            const PixelBuffer lower = SolidImage(kWidth, kHeight / 2, kGreen);
            pixels.rgba.insert(pixels.rgba.end(), lower.rgba.begin(), lower.rgba.end());
            backend.TakeRenderCounters();
            const IntrusivePtr<ITexture> full = backend.CreateTexture(pixels.rgba.data(), kWidth, kHeight);
            ASSERT_TRUE(full);
            EXPECT_EQ(full->GetMipLevelCount(), 3u);
            EXPECT_EQ(full->GetMemoryUsage(), MipChain::ChainBytes(kWidth, kHeight, 3));
            EXPECT_EQ(backend.TakeRenderCounters().textureUploadBytes, MipChain::ChainBytes(kWidth, kHeight, 3));
            const PixelBuffer first = ReadTexture(*full, 0);
            ExpectPixel(first, 0, 0, kRed);
            ExpectPixel(first, kWidth - 1, kHeight - 1, kGreen);
            const MipChain chain(pixels.rgba.data(), kWidth, kHeight, TextureMips::Full());
            const uint8_t* smallest = chain.GetLevel(2).data();
            ExpectPixel(ReadTexture(*full, 2), 0, 0, Color{smallest[0], smallest[1], smallest[2], smallest[3]});

            const IntrusivePtr<ITexture> flat = backend.CreateTexture(pixels.rgba.data(), kWidth, kHeight, TextureMips::None());
            ASSERT_TRUE(flat);
            EXPECT_EQ(flat->GetMipLevelCount(), 1u);

            backend.TakeRenderCounters();
            EXPECT_FALSE(backend.CreateTexture(pixels.rgba.data(), 0, kHeight));
            EXPECT_FALSE(backend.CreateTexture(pixels.rgba.data(), kBeyondAnyDevice, 1));
            EXPECT_FALSE(backend.CreateTexture(nullptr, kWidth, kHeight));
            EXPECT_EQ(backend.TakeRenderCounters().textureUploadBytes, 0u);
        });
    }

    // The bytes of a data texture are numbers: its levels are their plain average, which an average in linear light is not
    TEST(WebGlResourceTest, ADataTextureAveragesItsBytesAsTheyAre) {
        WithWebGlBackend(kSide, kSide, [](WebGlRendererBackend& backend) {
            const Array<uint8_t, 8> pixels{0, 0, 0, 255, 200, 100, 60, 255};
            const IntrusivePtr<ITexture> data = backend.CreateDataTexture(pixels.data(), 2, 1);
            ASSERT_TRUE(data);
            EXPECT_EQ(data->GetMipLevelCount(), 2u);
            ExpectPixel(ReadTexture(*data, 1), 0, 0, Color{100, 50, 30, 255});
        });
    }

    TEST(WebGlResourceTest, ABoundTargetIsTheOutputAndStartsWithTheColourOfClear) {
        WithWebGlBackend(kSide, kSide, [](WebGlRendererBackend& backend) {
            const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kTextureWidth, kTextureHeight);
            ASSERT_TRUE(target);
            EXPECT_EQ(target->GetWidth(), kTextureWidth);
            EXPECT_EQ(target->GetHeight(), kTextureHeight);
            EXPECT_NE(target->GetImGuiTextureId(), nullptr);

            // Between frames nothing is bound
            backend.SetRenderTarget(target.Get());
            EXPECT_EQ(backend.GetOutputWidth(), static_cast<float>(kSide));

            const PixelBuffer back = CaptureFrame(backend, kBackground, [&] {
                backend.Clear(kGreen);
                backend.SetRenderTarget(target.Get());
                EXPECT_EQ(backend.GetOutputWidth(), static_cast<float>(kTextureWidth));
                EXPECT_EQ(backend.GetOutputHeight(), static_cast<float>(kTextureHeight));
                backend.UnsetRenderTarget();
                EXPECT_EQ(backend.GetOutputWidth(), static_cast<float>(kSide));
            });
            ExpectPixel(back, kSide / 2, kSide / 2, kBackground);
            ExpectPixel(ReadWebGlTarget(*target), kTextureWidth - 1, kTextureHeight - 1, kGreen);

            // The colour of a Clear() serves one binding, and a target left bound is unbound at the present
            CaptureFrame(backend, kBackground, [&] { backend.SetRenderTarget(target.Get()); });
            EXPECT_EQ(backend.GetOutputWidth(), static_cast<float>(kSide));
            ExpectPixel(ReadWebGlTarget(*target), 0, 0, kBlack);

            EXPECT_FALSE(backend.CreateRenderTarget(0, kTextureHeight));
            EXPECT_FALSE(backend.CreateRenderTarget(kTextureWidth, kBeyondAnyDevice));
        });
    }

    // The second start gets the context object of the first: what is left of that one is neither drawn nor drawn into
    TEST(WebGlResourceTest, WhatOutlivesDestroyIsHarmless) {
        WithWebGlBackend(kSide, kSide, [](WebGlRendererBackend& backend) {
            const PixelBuffer pixels = SolidImage(kTextureWidth, kTextureHeight, kRed);
            const IntrusivePtr<ITexture> texture = backend.CreateTexture(pixels.rgba.data(), kTextureWidth, kTextureHeight);
            IntrusivePtr<ITexture> dropped = backend.CreateTexture(pixels.rgba.data(), kTextureWidth, kTextureHeight);
            const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kSide, kSide);
            ASSERT_TRUE(texture && dropped && target);
            const GLuint textureName = static_cast<const WebGlTexture&>(*texture).GetGlTexture();
            const GLuint droppedName = static_cast<const WebGlTexture&>(*dropped).GetGlTexture();
            dropped = {};
            EXPECT_EQ(glIsTexture(droppedName), static_cast<GLboolean>(GL_FALSE));

            backend.BeginFrame(kBackground);
            backend.SetRenderTarget(target.Get());
            backend.Destroy();
            EXPECT_EQ(texture->GetNativeHandle(), nullptr);
            EXPECT_EQ(target->GetImGuiTextureId(), nullptr);
            EXPECT_EQ(backend.GetOutputWidth(), 0.0f);
            EXPECT_FALSE(backend.CreateTexture(pixels.rgba.data(), kTextureWidth, kTextureHeight));
            EXPECT_FALSE(backend.CreateRenderTarget(kSide, kSide));

            ASSERT_TRUE(backend.InitializeOffscreen(kSide, kSide));
            EXPECT_EQ(glIsTexture(textureName), static_cast<GLboolean>(GL_FALSE));
            backend.TakeRenderCounters();
            CaptureFrame(backend, kBackground, [&] {
                backend.SetRenderTarget(target.Get());
                EXPECT_EQ(backend.GetOutputWidth(), static_cast<float>(kSide));
                backend.DrawTexture(*texture, nullptr, 0.0f, 0.0f, 4.0f, 4.0f);
                backend.UnsetRenderTarget();
            });
            EXPECT_EQ(backend.TakeRenderCounters().drawCalls, 0u);
        });
    }

    TEST(WebGlResourceTest, AFileLoadedThroughTheResourceManagerHasItsPixelsAndTheMipsItsFileAsksFor) {
        EngineEnvironment::EnsureCoreServices();
        WithWebGlBackend(kSide, kSide, [](WebGlRendererBackend& backend) {
            const ActiveRenderer active(backend);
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
                ExpectPixel(ReadTexture(*texture, 0), kTextureWidth / 2, kTextureHeight / 2, kRed);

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

    // The files of a model keep their pictures as PNG or JPEG in memory, which the renderer decodes
    TEST(WebGlResourceTest, APictureInMemoryIsDecoded) {
        WithWebGlBackend(kSide, kSide, [](WebGlRendererBackend& backend) {
            const std::expected<PngImage, String> png = EncodePng(SolidImage(kTextureWidth, kTextureHeight, kRed), 0);
            ASSERT_TRUE(png) << png.error().c_str();
            const std::expected<PixelBuffer, String> decoded = backend.DecodeImage({png->bytes.data(), png->bytes.size()}, kSide);
            ASSERT_TRUE(decoded) << decoded.error().c_str();
            EXPECT_EQ(decoded->width, kTextureWidth);
            EXPECT_EQ(decoded->height, kTextureHeight);
            ExpectPixel(*decoded, 0, 0, kRed);
        });
    }

}  // namespace BECore::Tests
