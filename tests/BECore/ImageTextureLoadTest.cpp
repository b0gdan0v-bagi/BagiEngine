#include <BECore/File/File.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/MipChain.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/DataTexturePath.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <Common/EngineEnvironment.h>
#include <Common/MachineProbes.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/ResourceDrain.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <CoreSDL/CookedTexture.h>
#include <CoreSDL/ImageLoadJob.h>
#include <CoreSDL/SDLMainWindow.h>
#include <CoreSDL/SDLRendererBackend.h>
#include <CoreSDL/SDLScreenshot.h>
#include <CoreSDL/SDLTextureLoader.h>
#include <SDL3/SDL.h>
#include <TextureCook/TextureEncoder.h>
#include <cstdlib>

namespace BECore::Tests {

    namespace {

        constexpr const char* kWindowConfig = "config/SDLWindowConfig.xml";
        constexpr uint32_t kTextureWidth = 16;
        constexpr uint32_t kTextureHeight = 8;
        constexpr uint32_t kLevels = 5;
        constexpr float kDrawnSide = 32.0f;
        const Color kBackground{10, 20, 30, 255};
        const Color kRed{255, 0, 0, 255};
        /// Of the cooked files, a colour the picture does not have: it tells which of the two was read
        const Color kGreen{0, 255, 0, 255};
        /// A channel of one flat colour after the block compression and back
        constexpr int32_t kCookedBound = 8;

        PixelBuffer FlatPicture(const Color& color) {
            PixelBuffer image;
            image.width = kTextureWidth;
            image.height = kTextureHeight;
            for (uint32_t pixel = 0; pixel < kTextureWidth * kTextureHeight; ++pixel) {
                image.rgba.insert(image.rgba.end(), {color.r, color.g, color.b, color.a});
            }
            return image;
        }

        String WritePng(const TestTempFolder& folder, const char* name) {
            const PixelBuffer image = FlatPicture(kRed);
            const std::expected<PngImage, String> png = EncodePng(image, 0);
            if (!png) {
                ADD_FAILURE() << png.error().c_str();
                return {};
            }
            return folder.Write(name, String(reinterpret_cast<const char*>(png->bytes.data()), png->bytes.size()));
        }

        /// A green cooked file beside the picture at @p picture, with the source key of that picture under @p mips
        void WriteCooked(const String& picture, TextureMips mips = TextureMips::Full()) {
            const Vector<uint8_t> source = ReadFileBytes(Path(picture));
            ASSERT_FALSE(source.empty());
            PixelBuffer pixels = FlatPicture(kGreen);
            const RgbaImage image{pixels.width, pixels.height, std::move(pixels.rgba)};
            const MipChain chain(image.pixels.data(), image.width, image.height, mips);
            const auto file = EncodeCookedTexture(image, chain, CookedSourceKey({source.data(), source.size()}, mips));
            ASSERT_TRUE(file.has_value()) << file.error().c_str();
            const auto written = WriteFileAtomically(CookedTexturePath(picture), {file->data(), file->size()}, WriteDurability::Flushed);
            ASSERT_TRUE(written.has_value()) << written.error().c_str();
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
            if (const char* const skip = HeadlessSoftwareRendererSkip()) {
                GTEST_SKIP() << skip;
            }
            _window = New<SDLMainWindow>();
            _window->SetHeadless(true);
            if (!_window->Initialize(kWindowConfig)) {
                _window.Reset();
                FAIL() << "no headless window: " << SDL_GetError();
            }
            _renderer = New<SDLRendererBackend>();
            if (!_renderer->Initialize(*_window)) {
                _renderer.Reset();
                FAIL() << "no software renderer: " << SDL_GetError();
            }
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            _manager.RegisterLoader(New<SDLTextureLoader>());
        }

        void TearDown() override {
            // The loader and the textures go before the renderer their SDL textures belong to
            EXPECT_TRUE(Drain(_manager));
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
        void ExpectDrawn(ITexture& texture, const Color& color) {
            Optional<CaptureResult> captured;
            _renderer->BeginFrame(kBackground);
            _renderer->DrawTexture(texture, nullptr, 0.0f, 0.0f, kDrawnSide, kDrawnSide);
            _renderer->RequestCapture([&captured](CaptureResult result) { captured = std::move(result); });
            _renderer->Present();
            ASSERT_TRUE(captured && *captured) << "the frame was not captured";
            const PixelBuffer& frame = **captured;
            const size_t middle = (static_cast<size_t>(kDrawnSide / 2) * frame.width + static_cast<size_t>(kDrawnSide / 2)) * kBytesPerPixel;
            EXPECT_LE(std::abs(At(frame.rgba, middle) - color.r), kCookedBound);
            EXPECT_LE(std::abs(At(frame.rgba, middle + 1) - color.g), kCookedBound);
            EXPECT_LE(std::abs(At(frame.rgba, middle + 2) - color.b), kCookedBound);
        }

        IntrusivePtr<SDLMainWindow> _window;
        IntrusivePtr<SDLRendererBackend> _renderer;
        ResourceManager _manager;
    };

    TEST_F(ImageTextureLoadTest, TheFileIsReadOnThePoolAndUpdateOnlyUploads) {
        const TestTempFolder folder("image_texture_load");
        const ScopedContentMount mount(folder.Root());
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
        ExpectDrawn(texture, kRed);
    }

    TEST_F(ImageTextureLoadTest, ACookedFileOfThePictureIsReadInItsPlace) {
        const TestTempFolder folder("image_texture_cooked");
        const ScopedContentMount mount(folder.Root());
        const String path = WritePng(folder, "picture.png");
        ASSERT_NO_FATAL_FAILURE(WriteCooked(path));
        _renderer->TakeRenderCounters();

        const AsyncHandle<ITexture> handle = _manager.Request<ITexture>(path.c_str());
        ASSERT_TRUE(WaitUntil([this] { return _manager.GetDecodedCount() == 1; }));
        RemoveFileIfPresent(CookedTexturePath(path));  // decoded already: the upload reads nothing
        EXPECT_TRUE(Drain(_manager));

        ASSERT_TRUE(handle.IsReady());
        EXPECT_EQ(handle.Get()->GetMipLevelCount(), kLevels);
        EXPECT_EQ(_renderer->TakeRenderCounters().textureUploadBytes, MipChain::ChainBytes(kTextureWidth, kTextureHeight, kLevels));
        ExpectDrawn(*handle.Get(), kGreen);
    }

    TEST_F(ImageTextureLoadTest, ABlockingLoadReadsTheCookedFileWithTheLevelsOfItsSprites) {
        const TestTempFolder folder("image_texture_cooked_sync");
        const ScopedContentMount mount(folder.Root());
        const String path = WritePng(folder, "flat.png");
        SpriteEntry optOut;
        optOut.name = "ImageTextureLoadCookedOneLevel"_intern;
        optOut.texturePath = PoolString::Intern(path);
        optOut.mipmaps = false;
        CoreManager::GetTextureLibrary().AddOrUpdate(optOut);
        WriteCooked(path, TextureMips::None());

        const ResourceHandle<ITexture> texture = _manager.Load<ITexture>(path.c_str());
        CoreManager::GetTextureLibrary().Remove(optOut.name);

        ASSERT_TRUE(texture);
        EXPECT_EQ(texture->GetMipLevelCount(), 1u);
        ExpectDrawn(*texture, kGreen);
    }

    TEST_F(ImageTextureLoadTest, AStaleABrokenAndARefusedCookedFileLeaveThePicture) {
        const TestTempFolder folder("image_texture_not_cooked");
        const ScopedContentMount mount(folder.Root());
        // Cooked with other mips than the load asks for, as after a change of the sprites of the picture
        const String stale = WritePng(folder, "stale.png");
        ASSERT_NO_FATAL_FAILURE(WriteCooked(stale, TextureMips::None()));
        const String broken = WritePng(folder, "broken.png");
        folder.Write("broken.png.ktx2", "not a cooked texture");
        const String refused = WritePng(folder, "refused.png");
        ASSERT_NO_FATAL_FAILURE(WriteCooked(refused));
        SpriteEntry optOut;
        optOut.name = "ImageTextureLoadNotCompressed"_intern;
        optOut.texturePath = PoolString::Intern(refused);
        optOut.compress = false;
        CoreManager::GetTextureLibrary().AddOrUpdate(optOut);

        for (const String& path : {stale, broken, refused}) {
            SCOPED_TRACE(path.c_str());
            const ResourceHandle<ITexture> texture = _manager.Load<ITexture>(path.c_str());
            ASSERT_TRUE(texture);
            EXPECT_EQ(texture->GetMipLevelCount(), kLevels);
            ExpectDrawn(*texture, kRed);
        }
        CoreManager::GetTextureLibrary().Remove(optOut.name);
    }

    TEST_F(ImageTextureLoadTest, ADataReadTakesThePictureAndNotItsCookedFile) {
        const TestTempFolder folder("image_texture_data");
        const ScopedContentMount mount(folder.Root());
        const String path = WritePng(folder, "picture.png");
        ASSERT_NO_FATAL_FAILURE(WriteCooked(path));
        const PoolString key = PoolString::Intern(DataTexturePath(path));

        const auto image = ReadTextureImage(key, MakeTextureLoadOptions(key));

        ASSERT_TRUE(image.has_value()) << image.error().c_str();
        const RgbaLevels& rgba = std::get<RgbaLevels>(*image);
        EXPECT_EQ(rgba.chain.GetContent(), TexelContent::Data);
        EXPECT_EQ(rgba.chain.GetLevelCount(), kLevels);
        const PixelBuffer picture = FlatPicture(kRed);
        EXPECT_EQ(rgba.image.pixels, picture.rgba);
    }

    TEST_F(ImageTextureLoadTest, ACookedFileWithoutItsPictureLoadsNothing) {
        const TestTempFolder folder("image_texture_orphan");
        const ScopedContentMount mount(folder.Root());
        const String path = WritePng(folder, "gone.png");
        ASSERT_NO_FATAL_FAILURE(WriteCooked(path));
        RemoveFileIfPresent(path);

        const AsyncHandle<ITexture> handle = _manager.Request<ITexture>(path.c_str());
        ASSERT_TRUE(Drain(_manager));

        EXPECT_TRUE(handle.IsFailed());
    }

    TEST_F(ImageTextureLoadTest, ABackgroundLoadHasTheLevelsItsSpritesAskFor) {
        const TestTempFolder folder("image_texture_mips");
        const ScopedContentMount mount(folder.Root());
        const String path = WritePng(folder, "flat.png");
        SpriteEntry optOut;
        optOut.name = "ImageTextureLoadOptOut"_intern;
        optOut.texturePath = PoolString::Intern(path);
        optOut.mipmaps = false;
        CoreManager::GetTextureLibrary().AddOrUpdate(optOut);

        const AsyncHandle<ITexture> handle = _manager.Request<ITexture>(path.c_str());
        EXPECT_TRUE(Drain(_manager));
        CoreManager::GetTextureLibrary().Remove(optOut.name);

        ASSERT_TRUE(handle.IsReady());
        EXPECT_EQ(handle.Get()->GetMipLevelCount(), 1u);
    }

    TEST_F(ImageTextureLoadTest, AMissingAndABrokenFileAreFailed) {
        const TestTempFolder folder("image_texture_broken");
        const ScopedContentMount mount(folder.Root());
        const String broken = folder.Write("broken.png", "not a picture");
        const String missing = folder.PathOf("missing.png");

        const AsyncHandle<ITexture> brokenHandle = _manager.Request<ITexture>(broken.c_str());
        const AsyncHandle<ITexture> missingHandle = _manager.Request<ITexture>(missing.c_str());
        ASSERT_TRUE(Drain(_manager));

        EXPECT_TRUE(brokenHandle.IsFailed());
        EXPECT_EQ(brokenHandle.Get(), nullptr);
        EXPECT_TRUE(missingHandle.IsFailed());
        EXPECT_EQ(missingHandle.Get(), nullptr);
    }

}  // namespace BECore::Tests
