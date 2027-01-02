#include <BECore/FileSystem/FakeFileWatchBackend.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/MipChain.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/DataTexturePath.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureHotReload.h>
#include <Common/EngineEnvironment.h>
#include <Common/FrameCapture.h>
#include <Common/MachineProbes.h>
#include <Common/ResourceDrain.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <CoreSDL/SDLMainWindow.h>
#include <CoreSDL/SDLRendererBackend.h>
#include <CoreSDL/SDLScreenshot.h>
#include <CoreSDL/SDLTexture.h>
#include <CoreSDL/SDLTextureLoader.h>
#include <Events/SDLEvents.h>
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

        /// The bytes of a PNG of one colour
        String PictureOf(uint32_t width, uint32_t height, const Color& color) {
            PixelBuffer image{width, height, {}};
            for (uint32_t pixel = 0; pixel < width * height; ++pixel) {
                image.rgba.insert(image.rgba.end(), {color.r, color.g, color.b, color.a});
            }
            const std::expected<PngImage, String> png = EncodePng(image, 0);
            if (!png) {
                ADD_FAILURE() << png.error().c_str();
                return {};
            }
            return String(reinterpret_cast<const char*>(png->bytes.data()), png->bytes.size());
        }

        /// PictureOf() over a file of the same name
        String WritePicture(const TestTempFolder& folder, const char* name, uint32_t width, uint32_t height, const Color& color) {
            return folder.Write(name, PictureOf(width, height, color));
        }

    }  // namespace

    /// Reloads of cached textures on the software renderer of a headless window, with a manager of its own
    class TextureHotReloadTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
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

        /// Updates the manager until no request is on the way
        [[nodiscard]] bool FinishRequests() {
            return Drain(_manager);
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
        const ScopedContentMount mount(folder.Root());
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
        const ScopedContentMount mount(folder.Root());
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
        const ScopedContentMount mount(folder.Root());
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
        const ScopedContentMount mount(folder.Root());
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
        const ScopedContentMount mount(folder.Root());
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
        const ScopedContentMount mount(folder.Root());
        const String path = WritePicture(folder, "picture.png", kNewSide, kNewSide, kRed);
        _renderer->TakeRenderCounters();

        const std::expected<bool, String> reloaded = _manager.ReloadTexture(PoolString::Intern(path));

        ASSERT_TRUE(reloaded.has_value()) << reloaded.error().c_str();
        EXPECT_FALSE(*reloaded);
        EXPECT_EQ(_manager.GetCache().GetCount(), 0u);
        EXPECT_EQ(_renderer->TakeRenderCounters().textureUploadBytes, 0u);
    }

    TEST_F(TextureHotReloadTest, ARequestDecodedBeforeAChangeReadsTheFileAgain) {
        const TestTempFolder folder("texture_reload_pending");
        const ScopedContentMount mount(folder.Root());
        const String path = WritePicture(folder, "picture.png", kOldWidth, kOldHeight, kRed);
        const AsyncHandle<ITexture> request = _manager.Request<ITexture>(path.c_str());
        ASSERT_TRUE(WaitUntil([this] { return _manager.GetDecodedCount() > 0; }));

        WritePicture(folder, "picture.png", kNewSide, kNewSide, kGreen);
        EXPECT_FALSE(_manager.ReloadTexture(PoolString::Intern(path)).value_or(true));
        ASSERT_TRUE(FinishRequests());

        const ResourceHandle<ITexture> texture = _manager.Load<ITexture>(path.c_str());
        ASSERT_TRUE(texture);
        EXPECT_TRUE(request.IsReady());
        EXPECT_FLOAT_EQ(texture->GetWidth(), static_cast<float>(kNewSide));
        ExpectDrawn(*texture, kGreen);
    }

    TEST_F(TextureHotReloadTest, ADeviceResetFreesWhatAReloadRetiredBeforeItMakesTextures) {
        ResourceManager& resources = CoreManager::GetResourceManager();  // the backend makes the textures of this one again
        const TestTempFolder folder("texture_reload_reset");
        const ScopedContentMount mount(folder.Root());
        const String path = WritePicture(folder, "picture.png", kOldWidth, kOldHeight, kRed);
        const ResourceHandle<ITexture> texture = resources.Load<ITexture>(path.c_str());
        ASSERT_TRUE(texture);
        auto* const old = static_cast<SDL_Texture*>(texture->GetNativeHandle());
        WritePicture(folder, "picture.png", kNewSide, kNewSide, kGreen);
        ASSERT_TRUE(resources.ReloadTexture(PoolString::Intern(path)).value_or(false));

        SDLEvents::RenderDeviceResetEvent::Emit(false);

        // SDL may give a new texture the address of the freed one, but not its size
        float width = 0.0f;
        float height = 0.0f;
        EXPECT_TRUE(!SDL_GetTextureSize(old, &width, &height) || width != static_cast<float>(kOldWidth));
        ExpectDrawn(*texture, kGreen);
        resources.Evict(path.c_str());
    }

    /// TextureHotReload over a content root of the test's own, watched over a fake backend and mounted for the loaders too
    class TextureFileWatchTest : public TextureHotReloadTest {
    protected:
        void SetUp() override {
            TextureHotReloadTest::SetUp();
            if (IsSkipped()) {
                return;
            }
            _base = AbsoluteNormalPath(TestTempDirectory("BagiEngineTextureHotReloadTest"));
            MakeEmptyDirectory(_base);
            Write(kOldWidth, kOldHeight, kRed);

            FileSystem& engine = CoreManager::GetFileSystem();
            _engineLayers = engine.GetMountLayers(MountPoints::assets);
            ASSERT_TRUE(engine.Mount(MountPoints::assets, _base / "root" / "assets"));
            _mounted = true;

            _fileSystem.AddContentRoot(_base / "root");
            _fileSystem.Initialize();
            _hotReload = MakeUnique<TextureHotReload>(_fileSystem, _manager);
            _backend = New<FakeFileWatchBackend>();
            _watcher.Start(_backend);
            _hotReload->StartWatching(_watcher);
        }

        void TearDown() override {
            _watcher.Stop();
            _hotReload.reset();
            if (_mounted) {
                FileSystem& engine = CoreManager::GetFileSystem();
                engine.Unmount(MountPoints::assets);
                for (const Path& layer : _engineLayers) {
                    engine.Mount(MountPoints::assets, layer);
                }
                RemoveDirectory(_base);
            }
            TextureHotReloadTest::TearDown();
        }

        static constexpr StringView kPicturePath = "assets/texture_hot_reload_test/picture.png";

        Path FileOf(const char* name) const {
            return _base / "root" / "assets" / "texture_hot_reload_test" / name;
        }

        void Write(uint32_t width, uint32_t height, const Color& color, const char* name = "picture.png") {
            WriteFile(FileOf(name), PictureOf(width, height, color));
        }

        /// What the platform reports for the file, taken and delivered past the settle window
        void Deliver(const char* name = "picture.png") {
            DeliverPath(FileOf(name));
        }

        void DeliverPath(const Path& path) {
            _backend->Emit(path);
            _now += 1.0;
            _watcher.Update(_now);
            _now += 1.0;
            _watcher.Update(_now);
        }

        ResourceHandle<ITexture> LoadPicture() {
            return _manager.Load<ITexture>(kPicturePath);
        }

        Path _base;
        FileSystem _fileSystem;
        FileWatcher _watcher{_fileSystem};
        IntrusivePtr<FakeFileWatchBackend> _backend;
        UniquePtr<TextureHotReload> _hotReload;
        Vector<Path> _engineLayers;  // of the engine's `assets` mount, while the test's folder is one of them
        double _now = 0.0;
        bool _mounted = false;
    };

    TEST_F(TextureFileWatchTest, APostedChangeReloadsTheCachedTexture) {
        const ResourceHandle<ITexture> texture = LoadPicture();
        ASSERT_TRUE(texture);

        Write(kNewSide, kNewSide, kGreen);
        Deliver();

        EXPECT_EQ(LoadPicture().Get(), texture.Get());
        EXPECT_FLOAT_EQ(texture->GetWidth(), static_cast<float>(kNewSide));
        ExpectDrawn(*texture, kGreen);
    }

    TEST_F(TextureFileWatchTest, AFolderReportedAsItselfReloadsTheTexturesBelowIt) {
        const ResourceHandle<ITexture> texture = LoadPicture();
        ASSERT_TRUE(texture);

        Write(kNewSide, kNewSide, kGreen);
        DeliverPath(FileOf("picture.png").Parent());

        EXPECT_EQ(LoadPicture().Get(), texture.Get());
        EXPECT_FLOAT_EQ(texture->GetWidth(), static_cast<float>(kNewSide));
        ExpectDrawn(*texture, kGreen);
    }

    TEST_F(TextureFileWatchTest, AChangeReachesAFileThatIsCachedOnlyAsData) {
        const ResourceHandle<ITexture> data = _manager.Load<ITexture>(DataTexturePath(kPicturePath).c_str());
        ASSERT_TRUE(data);
        EXPECT_TRUE(_hotReload->Takes(kPicturePath)) << "an eviction would take the texture from its holders";

        Write(kNewSide, kNewSide, kGreen);
        Deliver();
        EXPECT_FLOAT_EQ(data->GetWidth(), static_cast<float>(kNewSide));

        Write(kOldWidth, kOldHeight, kRed);
        DeliverPath(FileOf("picture.png").Parent());
        EXPECT_FLOAT_EQ(data->GetWidth(), static_cast<float>(kOldWidth));
        EXPECT_EQ(_manager.GetCache().GetCount(), 1u) << "no colour texture was made on the way";
    }

    TEST_F(TextureFileWatchTest, APendingDataRequestIsTakenAndReadsTheChangedFile) {
        const AsyncHandle<ITexture> request = _manager.Request<ITexture>(DataTexturePath(kPicturePath).c_str());
        ASSERT_TRUE(WaitUntil([this] { return _manager.GetDecodedCount() > 0; }));

        Write(kNewSide, kNewSide, kGreen);
        EXPECT_TRUE(_hotReload->Takes(kPicturePath));
        EXPECT_TRUE(_hotReload->Reload(kPicturePath));
        ASSERT_TRUE(FinishRequests());

        ASSERT_TRUE(request.IsReady());
        EXPECT_FLOAT_EQ(request.Get()->GetWidth(), static_cast<float>(kNewSide));
    }

    TEST_F(TextureHotReloadTest, EvictingAFileDropsItsDataTextureToo) {
        const TestTempFolder folder("texture_evict_data");
        const ScopedContentMount mount(folder.Root());
        const String path = WritePicture(folder, "picture.png", kNewSide, kNewSide, kRed);
        const String data = DataTexturePath(path);
        ASSERT_TRUE(_manager.Load<ITexture>(path.c_str()));
        ASSERT_TRUE(_manager.Load<ITexture>(data.c_str()));

        EXPECT_TRUE(_manager.Evict(path.c_str()));
        EXPECT_EQ(_manager.GetCache().GetCount(), 0u);

        ASSERT_TRUE(_manager.Load<ITexture>(data.c_str()));
        EXPECT_TRUE(_manager.Evict(path.c_str())) << "cached as data alone";
        EXPECT_EQ(_manager.GetCache().GetCount(), 0u);
    }

    TEST_F(TextureFileWatchTest, APendingRequestIsTakenAndReadsTheChangedFile) {
        const AsyncHandle<ITexture> request = _manager.Request<ITexture>(kPicturePath);
        ASSERT_TRUE(WaitUntil([this] { return _manager.GetDecodedCount() > 0; }));

        Write(kNewSide, kNewSide, kGreen);
        EXPECT_TRUE(_hotReload->Takes(kPicturePath)) << "an eviction would detach the load its holder waits for";
        EXPECT_TRUE(_hotReload->Reload(kPicturePath));
        ASSERT_TRUE(FinishRequests());

        ASSERT_TRUE(request.IsReady());
        EXPECT_EQ(LoadPicture().Get(), request.Get());
        EXPECT_FLOAT_EQ(request.Get()->GetWidth(), static_cast<float>(kNewSide));
    }

    TEST_F(TextureFileWatchTest, AFolderReportedAsItselfReadsAPendingRequestBelowItAgain) {
        const AsyncHandle<ITexture> request = _manager.Request<ITexture>(kPicturePath);
        ASSERT_TRUE(WaitUntil([this] { return _manager.GetDecodedCount() > 0; }));

        Write(kNewSide, kNewSide, kGreen);
        DeliverPath(FileOf("picture.png").Parent());
        ASSERT_TRUE(FinishRequests());

        ASSERT_TRUE(request.IsReady());
        EXPECT_FLOAT_EQ(request.Get()->GetWidth(), static_cast<float>(kNewSide));
    }

    TEST_F(TextureFileWatchTest, ABrokenFileIsReportedByApplyAndTheOldPictureStays) {
        const ResourceHandle<ITexture> texture = LoadPicture();
        ASSERT_TRUE(texture);

        WriteFile(FileOf("picture.png"), "not a picture");
        const Vector<AppliedFileChange> applied = _watcher.Apply();

        ASSERT_EQ(applied.size(), 1u);
        EXPECT_FALSE(applied.front().ok);
        EXPECT_FALSE(applied.front().error.empty());
        EXPECT_FLOAT_EQ(texture->GetWidth(), static_cast<float>(kOldWidth));
        ExpectDrawn(*texture, kRed);
    }

    TEST_F(TextureFileWatchTest, ARemovedFileAndAPictureNobodyLoadedDoNothing) {
        const ResourceHandle<ITexture> texture = LoadPicture();
        ASSERT_TRUE(texture);

        Write(kNewSide, kNewSide, kGreen, "unused.png");
        RemoveFileIfPresent(FileOf("picture.png"));
        const Vector<AppliedFileChange> applied = _watcher.Apply();

        ASSERT_EQ(applied.size(), 2u);
        EXPECT_TRUE(applied[0].ok);
        EXPECT_TRUE(applied[1].ok);
        EXPECT_EQ(_manager.GetCache().GetCount(), 1u);
        EXPECT_EQ(LoadPicture().Get(), texture.Get());
        ExpectDrawn(*texture, kRed);
    }

    TEST_F(TextureFileWatchTest, TakesOnlyACachedTextureOfAFileThatIsThere) {
        EXPECT_FALSE(_hotReload->Takes(kPicturePath)) << "nobody loaded it";
        ASSERT_TRUE(LoadPicture());
        EXPECT_TRUE(_hotReload->Takes(kPicturePath));

        const String outside(FileOf("picture.png").View());
        ASSERT_TRUE(_manager.Load<ITexture>(outside.c_str()));
        EXPECT_FALSE(_hotReload->Takes(outside.c_str())) << "not a path of the assets mount";

        _hotReload->StopWatching();
        EXPECT_FALSE(_hotReload->Takes(kPicturePath)) << "nothing watches";
        _hotReload->StartWatching(_watcher);
        RemoveFileIfPresent(FileOf("picture.png"));
        EXPECT_FALSE(_hotReload->Takes(kPicturePath)) << "the file is gone";
    }

    TEST_F(TextureFileWatchTest, AWatchMadeAfterwardsSeesTheReloadedTexture) {
        const ResourceHandle<ITexture> texture = LoadPicture();
        ASSERT_TRUE(texture);
        float seen = 0.0f;
        const FileWatchHandle watch = _watcher.WatchFile(kPicturePath, [&](FileChange&) { seen = texture->GetWidth(); });

        Write(kNewSide, kNewSide, kGreen);
        Deliver();
        EXPECT_FLOAT_EQ(seen, static_cast<float>(kNewSide));

        Write(kOldWidth, kOldHeight, kRed);
        _watcher.Apply();
        EXPECT_FLOAT_EQ(seen, static_cast<float>(kOldWidth));
    }

}  // namespace BECore::Tests
