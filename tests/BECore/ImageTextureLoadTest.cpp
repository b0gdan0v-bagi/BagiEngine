#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/MipChain.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <CoreSDL/SDLMainWindow.h>
#include <CoreSDL/SDLRendererBackend.h>
#include <CoreSDL/SDLScreenshot.h>
#include <CoreSDL/SDLTextureLoader.h>
#include <SDL3/SDL.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kWindowConfig = "config/SDLWindowConfig.xml";
        constexpr uint32_t kTextureWidth = 16;
        constexpr uint32_t kTextureHeight = 8;
        constexpr uint32_t kLevels = 5;
        constexpr float kDrawnSide = 32.0f;
        const Color kBackground{10, 20, 30, 255};
        const Color kRed{255, 0, 0, 255};

        String WritePng(const TestTempFolder& folder, const char* name) {
            PixelBuffer image;
            image.width = kTextureWidth;
            image.height = kTextureHeight;
            for (uint32_t pixel = 0; pixel < kTextureWidth * kTextureHeight; ++pixel) {
                image.rgba.insert(image.rgba.end(), {kRed.r, kRed.g, kRed.b, kRed.a});
            }
            const std::expected<PngImage, String> png = EncodePng(image, 0);
            if (!png) {
                ADD_FAILURE() << png.error().c_str();
                return {};
            }
            return folder.Write(name, String(reinterpret_cast<const char*>(png->bytes.data()), png->bytes.size()));
        }

    }  // namespace

    /// Background loads of image files on the software renderer of a headless window, with a manager of its own
    class ImageTextureLoadTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
#if BE_SINGLE_THREAD
            GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
            _window = New<SDLMainWindow>();
            _window->SetHeadless(true);
            if (!_window->Initialize(kWindowConfig)) {
                _window.Reset();
                GTEST_SKIP() << "no headless window: " << SDL_GetError();
            }
            _renderer = New<SDLRendererBackend>();
            if (!_renderer->Initialize(*_window)) {
                _renderer.Reset();
                GTEST_SKIP() << "no software renderer: " << SDL_GetError();
            }
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            _manager.RegisterLoader(New<SDLTextureLoader>());
        }

        void TearDown() override {
            // The loader and the textures go before the renderer their SDL textures belong to
            EXPECT_TRUE(Drain());
            _manager.ClearCache();
            CoreManager::GetRendererManager().SetRenderer({});
            if (_renderer) {
                _renderer->Destroy();
            }
            if (_window) {
                _window->Destroy();
            }
        }

        [[nodiscard]] bool Drain() {
            return WaitUntil([this] {
                _manager.Update();
                return _manager.GetPendingCount() == 0;
            });
        }

        IntrusivePtr<SDLMainWindow> _window;
        IntrusivePtr<SDLRendererBackend> _renderer;
        ResourceManager _manager;
    };

    TEST_F(ImageTextureLoadTest, TheFileIsReadOnThePoolAndUpdateOnlyUploads) {
        const TestTempFolder folder("image_texture_load");
        const String path = WritePng(folder, "picture.png");
        _renderer->TakeRenderCounters();

        const AsyncHandle<ITexture> handle = _manager.Request<ITexture>(path.c_str());
        // Nothing runs the main thread's tasks here, so what gets decoded was decoded on the pool
        ASSERT_TRUE(WaitUntil([this] { return _manager.GetDecodedCount() == 1; }));
        EXPECT_TRUE(handle.IsLoading());
        EXPECT_EQ(_renderer->TakeRenderCounters().textureUploadBytes, 0u);

        RemoveFileIfPresent(path);  // what Update() needs was read already
        _manager.Update();

        ASSERT_TRUE(handle.IsReady());
        ITexture& texture = *handle.Get();
        EXPECT_FLOAT_EQ(texture.GetWidth(), static_cast<float>(kTextureWidth));
        EXPECT_FLOAT_EQ(texture.GetHeight(), static_cast<float>(kTextureHeight));
        EXPECT_EQ(texture.GetMipLevelCount(), kLevels);
        EXPECT_EQ(_renderer->TakeRenderCounters().textureUploadBytes, MipChain::ChainBytes(kTextureWidth, kTextureHeight, kLevels));

        Optional<CaptureResult> captured;
        _renderer->BeginFrame(kBackground);
        _renderer->DrawTexture(texture, nullptr, 0.0f, 0.0f, kDrawnSide, kDrawnSide);
        _renderer->RequestCapture([&captured](CaptureResult result) { captured = std::move(result); });
        _renderer->Present();
        ASSERT_TRUE(captured && *captured) << "the frame was not captured";
        const PixelBuffer& frame = **captured;
        const size_t middle = (static_cast<size_t>(kDrawnSide / 2) * frame.width + static_cast<size_t>(kDrawnSide / 2)) * kBytesPerPixel;
        EXPECT_EQ(At(frame.rgba, middle), kRed.r);
        EXPECT_EQ(At(frame.rgba, middle + 1), kRed.g);
        EXPECT_EQ(At(frame.rgba, middle + 2), kRed.b);
    }

    TEST_F(ImageTextureLoadTest, ABackgroundLoadHasTheLevelsItsSpritesAskFor) {
        const TestTempFolder folder("image_texture_mips");
        const String path = WritePng(folder, "flat.png");
        SpriteEntry optOut;
        optOut.name = "ImageTextureLoadOptOut"_intern;
        optOut.texturePath = PoolString::Intern(path);
        optOut.mipmaps = false;
        CoreManager::GetTextureLibrary().AddOrUpdate(optOut);

        const AsyncHandle<ITexture> handle = _manager.Request<ITexture>(path.c_str());
        EXPECT_TRUE(Drain());
        CoreManager::GetTextureLibrary().Remove(optOut.name);

        ASSERT_TRUE(handle.IsReady());
        EXPECT_EQ(handle.Get()->GetMipLevelCount(), 1u);
    }

    TEST_F(ImageTextureLoadTest, AMissingAndABrokenFileAreFailed) {
        const TestTempFolder folder("image_texture_broken");
        const String broken = folder.Write("broken.png", "not a picture");
        const String missing = folder.PathOf("missing.png");

        const AsyncHandle<ITexture> brokenHandle = _manager.Request<ITexture>(broken.c_str());
        const AsyncHandle<ITexture> missingHandle = _manager.Request<ITexture>(missing.c_str());
        ASSERT_TRUE(Drain());

        EXPECT_TRUE(brokenHandle.IsFailed());
        EXPECT_EQ(brokenHandle.Get(), nullptr);
        EXPECT_TRUE(missingHandle.IsFailed());
        EXPECT_EQ(missingHandle.Get(), nullptr);
    }

}  // namespace BECore::Tests
