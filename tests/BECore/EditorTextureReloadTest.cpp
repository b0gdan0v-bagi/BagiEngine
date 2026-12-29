#include <BECore/AssetInspectorProbe.h>
#include <BECore/Control/ControlBuiltins.h>
#include <BECore/FileSystem/FakeFileWatchBackend.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureHotReload.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/UI/UISprite.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/MachineProbes.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <CoreSDL/SDLMainWindow.h>
#include <CoreSDL/SDLRendererBackend.h>
#include <CoreSDL/SDLTextureLoader.h>
#include <SDL3/SDL.h>
#include <Widgets/AssetBrowser/AssetBrowserPanelModel.h>
#include <Widgets/AssetInspector/AssetInspectorWidget.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/TextureEditor/SpriteAtlas.h>
#include <Widgets/TextureEditor/SpriteImage.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kWindowConfig = "config/SDLWindowConfig.xml";
        constexpr uint32_t kOldSide = 16;
        constexpr uint32_t kNewSide = 4;
        constexpr StringView kFolder = "assets/editor_texture_reload_test";
        constexpr StringView kPicturePath = "assets/editor_texture_reload_test/hero.png";
        constexpr StringView kOtherPicturePath = "assets/editor_texture_reload_test/other.png";
        // Entries of the app's own library, which a UISprite reads: TearDown removes them
        constexpr StringView kHeroSprite = "editor_reload_hero";
        constexpr StringView kOtherSprite = "editor_reload_other";

        /// The engine's PNG loader on CoreManager's resource manager, only while a case of this file runs: a loader cannot be taken back
        class SwitchedTextureLoader final : public IResourceLoader {
        public:
            static inline bool enabled = false;

            [[nodiscard]] bool CanLoad(StringView extension) const override {
                return enabled && _loader->CanLoad(extension);
            }

            Task<IntrusivePtr<IResource>> LoadAsync(PoolString path) override {
                return _loader->LoadAsync(path);
            }

            IntrusivePtr<IResource> LoadSync(PoolString path) override {
                return _loader->LoadSync(path);
            }

        private:
            IntrusivePtr<SDLTextureLoader> _loader = New<SDLTextureLoader>();
        };

    }  // namespace

    /**
     * @brief The editor's own changes of a picture with the default eviction: CoreManager's cache and TextureHotReload, whose watch is active over a
     * fake backend. No case but the last delivers a notice, as when the watch is late or lost the change
     */
    class EditorTextureReloadTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
            static const bool registered = [] {
                CoreManager::GetResourceManager().RegisterLoader(New<SwitchedTextureLoader>());
                return true;
            }();
            static_cast<void>(registered);
        }

        void SetUp() override {
            if (!HasDummyVideoDriver()) {
                GTEST_SKIP() << kNoDummyVideoDriverSkip;
            }
            if (!HasSoftwareRenderDriver()) {
                GTEST_SKIP() << kNoSoftwareRenderDriverSkip;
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
            SwitchedTextureLoader::enabled = true;

            _dir = AbsoluteNormalPath(TestTempDirectory("editortexturereload"));
            MakeEmptyDirectory(_dir);
            MakeDirectory(_dir / "lower" / "assets");
            MakeDirectory(_dir / "game" / "assets");
            MakeDirectory(_dir / "src");
            _fileSystem.AddContentRoot(_dir / "lower");
            _fileSystem.AddContentRoot(_dir / "game");
            _fileSystem.Initialize();

            // TextureHotReload and the loader read CoreManager's file system, so both layers are there too
            FileSystem& engine = CoreManager::GetFileSystem();
            _engineLayers = engine.GetMountLayers(MountPoints::assets);
            ASSERT_TRUE(engine.Mount(MountPoints::assets, _dir / "lower" / "assets"));
            ASSERT_TRUE(engine.Mount(MountPoints::assets, _dir / "game" / "assets"));
            _mounted = true;

            _backend = New<FakeFileWatchBackend>();
            _watcher.Start(_backend);
            RegisterControlBuiltins(_service);
        }

        void TearDown() override {
            CoreManager::GetTextureLibrary().Remove(PoolString::Intern(kHeroSprite));
            CoreManager::GetTextureLibrary().Remove(PoolString::Intern(kOtherSprite));
            _browser.reset();
            _widget.Reset();
            CoreManager::GetTextureHotReload().StopWatching();
            _watcher.Stop();
            SwitchedTextureLoader::enabled = false;
            if (_renderer) {
                // The textures go before the renderer their SDL textures belong to
                CoreManager::GetResourceManager().ClearCache();
                CoreManager::GetRendererManager().SetRenderer({});
                _renderer->Destroy();
            }
            if (_window) {
                _window->Destroy();
            }
            if (_mounted) {
                FileSystem& engine = CoreManager::GetFileSystem();
                engine.Unmount(MountPoints::assets);
                for (const Path& layer : _engineLayers) {
                    engine.Mount(MountPoints::assets, layer);
                }
                RemoveDirectory(_dir);
            }
        }

        /// The watches start once the folders are there: a folder made later is not watched. The engine's watch comes first, as at start
        void Watch() {
            CoreManager::GetTextureHotReload().StartWatching(_watcher);
        }

        void MakeWidget() {
            _widget = New<AssetInspectorWidget>();
            _widget->GetHost().SetFileSystem(_fileSystem);
            _widget->GetHost().SetRegistry(_registry);
            _widget->GetHost().SetWatcher(_watcher);
            _widget->SetTextureLibrary(_library, []() { return true; });
            _widget->SetControlService(_service);
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString("<widget/>"));
            ASSERT_TRUE(_widget->Initialize(deserializer));
        }

        void MakeBrowser() {
            _browser = MakeUnique<AssetBrowserPanelModel>();
            _browser->SetFileSystem(_fileSystem);
            _browser->SetWatcher(_watcher);
            _browser->SetDocuments(_documents);
            _browser->Initialize();
            _browser->Update();
        }

        static void AddAppSprite(StringView name, StringView texturePath, uint32_t side, StringView atlas = {}) {
            SpriteEntry entry;
            entry.name = PoolString::Intern(name);
            entry.texturePath = PoolString::Intern(texturePath);
            entry.srcRect = Rect(0.0f, 0.0f, static_cast<float>(side), static_cast<float>(side));
            if (!atlas.empty()) {
                SpriteAtlasLink link;
                link.name = PoolString::Intern(atlas);
                entry.atlas = link;
            }
            CoreManager::GetTextureLibrary().AddOrUpdate(entry);
        }

        /// `asset_import` over hero.png with a picture of @p side, through the widget's own follow-up
        void ReplaceHero(uint32_t side) {
            MakeWidget();
            _widget->SetTextureLibrary(CoreManager::GetTextureLibrary(), []() { return true; });
            const Path source = _dir / "src" / "hero.png";
            WritePicture(source, side);
            const ControlReply replaced = Call("asset_import", Format("{{\"source\":\"{}\",\"folder\":\"{}\",\"replace\":true,\"personAgreed\":true}}", source.View(), kFolder));
            ASSERT_TRUE(replaced.IsOk()) << replaced.ErrorMessage().c_str();
        }

        ControlReply Call(StringView method, StringView params) {
            return CallControlText(_service, 1, method, params);
        }

        static void WritePicture(const Path& file, uint32_t side) {
            RgbaImage image;
            image.width = side;
            image.height = side;
            image.pixels.assign(static_cast<size_t>(side) * side * kBytesPerPixel, 200);
            EXPECT_TRUE(SaveRgbaPng(file, image).has_value());
        }

        Path FileOf(const char* root) const {
            return _dir / root / kFolder / "hero.png";
        }

        void Write(const char* root, uint32_t side) {
            MakeDirectory(_dir / root / kFolder);
            WritePicture(FileOf(root), side);
        }

        static ResourceHandle<ITexture> LoadPicture() {
            return CoreManager::GetResourceManager().Load<ITexture>(String(kPicturePath).c_str());
        }

        /// What the platform reports for the file, taken and delivered past the settle window
        void Deliver(const char* root) {
            _backend->Emit(FileOf(root));
            _now += 2.0 * kFileWatchSettleSeconds;
            _watcher.Update(_now);
            _now += 2.0 * kFileWatchSettleSeconds;
            _watcher.Update(_now);
        }

        IntrusivePtr<SDLMainWindow> _window;
        IntrusivePtr<SDLRendererBackend> _renderer;
        Path _dir;
        FileSystem _fileSystem;
        FileWatcher _watcher{_fileSystem};
        IntrusivePtr<FakeFileWatchBackend> _backend;
        InspectorProbes _probes;
        AssetInspectorRegistry _registry;
        TextureLibrary _library;
        ControlService _service;
        EditorDocuments _documents;
        IntrusivePtr<AssetInspectorWidget> _widget;
        UniquePtr<AssetBrowserPanelModel> _browser;
        Vector<Path> _engineLayers;  // of the engine's `assets` mount, while the test's folders are among them
        double _now = 1.0;
        bool _mounted = false;
    };

    TEST_F(EditorTextureReloadTest, ARescanReloadsACachedTextureTheWatchMissed) {
        Write("game", kOldSide);
        Watch();
        _registry.RegisterKind("probe"_intern, AssetKind::Texture, _probes.Factory());
        ASSERT_NO_FATAL_FAILURE(MakeWidget());
        const ResourceHandle<ITexture> texture = LoadPicture();
        ASSERT_TRUE(texture);
        ASSERT_EQ(_widget->GetHost().Open(kPicturePath).outcome, AssetOpenOutcome::Opened);

        Write("game", kNewSide);
        EditorCommandEvent::Emit(EditorCommandIds::kAssetBrowserRescan);
        _widget->GetHost().ApplyPending();

        EXPECT_EQ(LoadPicture().Get(), texture.Get());
        EXPECT_FLOAT_EQ(texture->GetWidth(), static_cast<float>(kNewSide));
    }

    TEST_F(EditorTextureReloadTest, AnImportOverAFailedLoadReadsTheFileAtTheCall) {
        MakeDirectory(_dir / "game" / kFolder);
        Watch();
        ASSERT_NO_FATAL_FAILURE(MakeWidget());
        const ResourceHandle<ITexture> texture = LoadPicture();
        ASSERT_TRUE(texture);
        ASSERT_EQ(texture->GetState(), ResourceState::Failed);

        WritePicture(_dir / "src" / "hero.png", kNewSide);
        const Path source = _dir / "src" / "hero.png";
        const ControlReply imported = Call("asset_import", Format("{{\"source\":\"{}\",\"folder\":\"{}\"}}", source.View(), kFolder));

        ASSERT_TRUE(imported.IsOk()) << imported.ErrorMessage().c_str();
        EXPECT_EQ(LoadPicture()->GetState(), ResourceState::Loaded);
        EXPECT_EQ(texture->GetState(), ResourceState::Loaded);
    }

    TEST_F(EditorTextureReloadTest, ADeleteOverALowerLayersFileReadsThatFileAtTheCall) {
        Write("lower", kNewSide);
        Write("game", kOldSide);
        Watch();
        ASSERT_NO_FATAL_FAILURE(MakeWidget());
        const ResourceHandle<ITexture> texture = LoadPicture();
        ASSERT_TRUE(texture);

        const ControlReply deleted = Call("asset_delete", Format("{{\"path\":\"{}\"}}", kPicturePath));

        ASSERT_TRUE(deleted.IsOk()) << deleted.ErrorMessage().c_str();
        EXPECT_EQ(LoadPicture().Get(), texture.Get());
        EXPECT_FLOAT_EQ(texture->GetWidth(), static_cast<float>(kNewSide));
    }

    TEST_F(EditorTextureReloadTest, TheBrowsersDeleteReadsTheLowerLayersFileAtTheCall) {
        Write("lower", kNewSide);
        Write("game", kOldSide);
        Watch();
        MakeBrowser();
        const ResourceHandle<ITexture> texture = LoadPicture();
        ASSERT_TRUE(texture);

        _browser->SelectAsset(kPicturePath);
        _browser->RunCommand(PoolString(EditorCommandIds::kAssetBrowserDelete).ToStringView(), {});
        _browser->RunCommand(PoolString(EditorCommandIds::kAssetBrowserConfirm).ToStringView(), {});

        ASSERT_FALSE(IsFile(FileOf("game")));
        EXPECT_EQ(LoadPicture().Get(), texture.Get());
        EXPECT_FLOAT_EQ(texture->GetWidth(), static_cast<float>(kNewSide));
    }

    TEST_F(EditorTextureReloadTest, AUiSpriteTakesTheNewSizeOfAReplacedPicture) {
        Write("game", kOldSide);
        AddAppSprite(kHeroSprite, kPicturePath, kOldSide);
        UISprite sprite;
        ASSERT_NE(sprite.Resolve(PoolString::Intern(kHeroSprite)), nullptr);
        ASSERT_EQ(sprite.GetSource(), Rect(0.0f, 0.0f, kOldSide, kOldSide));

        ASSERT_NO_FATAL_FAILURE(ReplaceHero(kNewSide));

        ASSERT_NE(sprite.Resolve(PoolString::Intern(kHeroSprite)), nullptr);
        EXPECT_EQ(sprite.GetSource(), Rect(0.0f, 0.0f, kNewSide, kNewSide));
    }

    TEST_F(EditorTextureReloadTest, AUiSpriteFollowsItsCellInARepackedAtlas) {
        constexpr uint32_t kOtherSide = 8;
        Write("game", kNewSide);
        WritePicture(_dir / "game" / kFolder / "other.png", kOtherSide);
        AddAppSprite(kHeroSprite, kPicturePath, kNewSide, "editor_reload_group");
        AddAppSprite(kOtherSprite, kOtherPicturePath, kOtherSide, "editor_reload_group");
        const auto resolve = [this](StringView path) { return _fileSystem.ResolvePath(path); };
        const auto packed = WriteAtlas(CoreManager::GetTextureLibrary(), "editor_reload_group", {}, AtlasIo{_dir / "game" / "assets", resolve});
        ASSERT_TRUE(packed.has_value()) << packed.error().c_str();
        const PoolString other = PoolString::Intern(kOtherSprite);
        const Rect before = CoreManager::GetTextureLibrary().GetSprite(other)->srcRect;
        UISprite sprite;
        ASSERT_NE(sprite.Resolve(other), nullptr);
        ASSERT_EQ(sprite.GetSource(), before);

        // The larger picture is packed first, so the other one moves
        ASSERT_NO_FATAL_FAILURE(ReplaceHero(kOldSide));

        const Rect after = CoreManager::GetTextureLibrary().GetSprite(other)->srcRect;
        ASSERT_NE(after, before);
        ASSERT_NE(sprite.Resolve(other), nullptr);
        EXPECT_EQ(sprite.GetSource(), after);
    }

    TEST_F(EditorTextureReloadTest, ANoticeLeavesACachedTextureInTheCacheAndOneOfARemovedFileEvictsIt) {
        Write("game", kOldSide);
        Watch();
        MakeBrowser();
        const ResourceHandle<ITexture> texture = LoadPicture();
        ASSERT_TRUE(texture);
        const ResourceCache& cache = CoreManager::GetResourceManager().GetCache();
        const PoolString key = PoolString::Intern(kPicturePath);

        Write("game", kNewSide);
        Deliver("game");

        EXPECT_TRUE(cache.Holds(key, texture.Get()));
        EXPECT_FLOAT_EQ(texture->GetWidth(), static_cast<float>(kNewSide));

        RemoveFileIfPresent(FileOf("game"));
        Deliver("game");

        EXPECT_FALSE(cache.Contains(key));
    }

}  // namespace BECore::Tests
