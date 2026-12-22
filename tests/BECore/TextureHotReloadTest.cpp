#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/MipChain.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/EngineEnvironment.h>
#include <Common/FrameCapture.h>
#include <Common/TempPath.h>
#include <CoreSDL/SDLMainWindow.h>
#include <CoreSDL/SDLRendererBackend.h>
#include <CoreSDL/SDLScreenshot.h>
#include <CoreSDL/SDLTexture.h>
#include <CoreSDL/SDLTextureLoader.h>
#include <SDL3/SDL.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kWindowConfig = "config/SDLWindowConfig.xml";
        constexpr uint32_t kOldWidth = 16;
        constexpr uint32_t kOldHeight = 8;
        constexpr uint32_t kOldLevels = 5;
        constexpr uint32_t kNewSide = 4;
        constexpr uint32_t kNewLevels = 3;
        constexpr float kDrawnSide = 32.0f;
        const Color kBackground{10, 20, 30, 255};
        const Color kWhite{255, 255, 255, 255};
        const Color kRed{255, 0, 0, 255};
        const Color kGreen{0, 255, 0, 255};

        /// A PNG of one colour, over a file of the same name
        String WritePicture(const TestTempFolder& folder, const char* name, uint32_t width, uint32_t height, const Color& color) {
            PixelBuffer image{width, height, {}};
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

    /// Reloads of cached textures on the software renderer of a headless window, with a manager of its own
    class TextureHotReloadTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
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
            // The textures go before the renderer their SDL textures belong to
            _manager.ClearCache();
            CoreManager::GetRendererManager().SetRenderer({});
            if (_renderer) {
                _renderer->Destroy();
            }
            if (_window) {
                _window->Destroy();
            }
        }

        /// Draws @p texture and expects @p color in the middle of it
        void ExpectDrawn(ITexture& texture, const Color& color, const Color& tint = kWhite) {
            const PixelBuffer frame = CaptureFrame(*_renderer, kBackground, [&] { _renderer->DrawTexture(texture, nullptr, 0.0f, 0.0f, kDrawnSide, kDrawnSide, tint); });
            constexpr auto middle = static_cast<uint32_t>(kDrawnSide / 2);
            ExpectPixel(frame, middle, middle, color);
        }

        IntrusivePtr<SDLMainWindow> _window;
        IntrusivePtr<SDLRendererBackend> _renderer;
        ResourceManager _manager;
    };

    TEST_F(TextureHotReloadTest, TheSameHandleShowsTheNewPicture) {
        const TestTempFolder folder("texture_reload");
        const String path = WritePicture(folder, "picture.png", kOldWidth, kOldHeight, kRed);
        const ResourceHandle<ITexture> texture = _manager.Load<ITexture>(path.c_str());
        ASSERT_TRUE(texture);
        EXPECT_EQ(texture->GetMipLevelCount(), kOldLevels);
        ExpectDrawn(*texture, kRed);

        WritePicture(folder, "picture.png", kNewSide, kNewSide, kGreen);
        const std::expected<bool, String> reloaded = _manager.ReloadTexture(PoolString::Intern(path));

        ASSERT_TRUE(reloaded.has_value()) << reloaded.error().c_str();
        EXPECT_TRUE(*reloaded);
        EXPECT_EQ(_manager.Load<ITexture>(path.c_str()).Get(), texture.Get());
        EXPECT_FLOAT_EQ(texture->GetWidth(), static_cast<float>(kNewSide));
        EXPECT_FLOAT_EQ(texture->GetHeight(), static_cast<float>(kNewSide));
        EXPECT_EQ(texture->GetMipLevelCount(), kNewLevels);
        EXPECT_EQ(texture->GetMemoryUsage(), MipChain::ChainBytes(kNewSide, kNewSide, kNewLevels));
        ExpectDrawn(*texture, kGreen);
    }

    TEST_F(TextureHotReloadTest, TheOldTexturesLiveUntilTheNextUpdate) {
        const TestTempFolder folder("texture_reload_retired");
        const String path = WritePicture(folder, "picture.png", kOldWidth, kOldHeight, kRed);
        const ResourceHandle<ITexture> texture = _manager.Load<ITexture>(path.c_str());
        ASSERT_TRUE(texture);
        auto* const old = static_cast<SDL_Texture*>(texture->GetNativeHandle());

        WritePicture(folder, "picture.png", kNewSide, kNewSide, kGreen);
        ASSERT_TRUE(_manager.ReloadTexture(PoolString::Intern(path)).value_or(false));

        // A draw list of the running frame may still name it
        float width = 0.0f;
        float height = 0.0f;
        EXPECT_NE(texture->GetNativeHandle(), old);
        EXPECT_TRUE(SDL_GetTextureSize(old, &width, &height));
        EXPECT_FLOAT_EQ(width, static_cast<float>(kOldWidth));

        _manager.Update();
        // SDL refuses a destroyed texture by its table of live objects, without reading it
        EXPECT_FALSE(SDL_GetTextureSize(old, &width, &height));
    }

    TEST_F(TextureHotReloadTest, TheNextDrawModulatesTheNewTexture) {
        const TestTempFolder folder("texture_reload_tint");
        const String path = WritePicture(folder, "picture.png", kNewSide, kNewSide, kWhite);
        const ResourceHandle<ITexture> texture = _manager.Load<ITexture>(path.c_str());
        ASSERT_TRUE(texture);
        const Color cyan{0, 255, 255, 255};
        ExpectDrawn(*texture, cyan, cyan);

        WritePicture(folder, "picture.png", kNewSide, kNewSide, Color{255, 255, 0, 255});
        ASSERT_TRUE(_manager.ReloadTexture(PoolString::Intern(path)).value_or(false));

        ExpectDrawn(*texture, kGreen, cyan);
    }

    TEST_F(TextureHotReloadTest, AFileThatDoesNotDecodeLeavesTheOldPicture) {
        const TestTempFolder folder("texture_reload_broken");
        const String path = WritePicture(folder, "picture.png", kOldWidth, kOldHeight, kRed);
        const ResourceHandle<ITexture> texture = _manager.Load<ITexture>(path.c_str());
        ASSERT_TRUE(texture);

        folder.Write("picture.png", "not a picture");
        const std::expected<bool, String> reloaded = _manager.ReloadTexture(PoolString::Intern(path));

        ASSERT_FALSE(reloaded.has_value());
        EXPECT_FALSE(reloaded.error().empty());
        EXPECT_FLOAT_EQ(texture->GetWidth(), static_cast<float>(kOldWidth));
        ExpectDrawn(*texture, kRed);
    }

    TEST_F(TextureHotReloadTest, ATextureThatFailedToLoadDrawsAfterItsFileIsFixed) {
        const TestTempFolder folder("texture_reload_fixed");
        const String path = folder.Write("picture.png", "not a picture");
        const ResourceHandle<ITexture> texture = _manager.Load<ITexture>(path.c_str());
        ASSERT_TRUE(texture);
        ASSERT_EQ(texture->GetState(), ResourceState::Failed);

        WritePicture(folder, "picture.png", kNewSide, kNewSide, kGreen);
        ASSERT_TRUE(_manager.ReloadTexture(PoolString::Intern(path)).value_or(false));

        EXPECT_EQ(texture->GetState(), ResourceState::Loaded);
        ExpectDrawn(*texture, kGreen);
    }

    TEST_F(TextureHotReloadTest, APathNobodyLoadedIsLeftAlone) {
        const TestTempFolder folder("texture_reload_unloaded");
        const String path = WritePicture(folder, "picture.png", kNewSide, kNewSide, kRed);
        _renderer->TakeRenderCounters();

        const std::expected<bool, String> reloaded = _manager.ReloadTexture(PoolString::Intern(path));

        ASSERT_TRUE(reloaded.has_value()) << reloaded.error().c_str();
        EXPECT_FALSE(*reloaded);
        EXPECT_EQ(_manager.GetCache().GetCount(), 0u);
        EXPECT_EQ(_renderer->TakeRenderCounters().textureUploadBytes, 0u);
    }

}  // namespace BECore::Tests
