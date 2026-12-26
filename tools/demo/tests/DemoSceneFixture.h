#pragma once

#include <Apps/AppManager.h>
#include <BECore/Animation/TweenManager.h>
#include <BECore/Application/CommandLine.h>
#include <BECore/Bindings/BindingsComponent.h>
#include <BECore/Bindings/BindingsLibrary.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIVars.h>
#include <Common/EngineEnvironment.h>
#include <Common/EvictProbe.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/UIInputEvents.h>
#include <CoreSDL/ImageFile.h>
#include <Demo/DemoNames.h>
#include <gtest/gtest.h>

namespace BECore::Demo::Tests {

    /// The view of every stress scene, which the RmlUi documents are laid out for
    inline constexpr float kStressViewWidth = 1920.0f;
    inline constexpr float kStressViewHeight = 1080.0f;

    /**
     * The shipped scene file of BagiDemo, with its node files and sprite library, in a scene manager on a RecordingRenderer, the DemoGame active and
     * showing the scene the command line asks for. The demo's assets are mounted over the engine's, for its screen documents; the renderer loads no
     * texture from a path, so a sprite draws only with a texture a case gives it (GiveTextures).
     */
    class DemoSceneFixture : public ::testing::Test {
    protected:
        static constexpr double kFrame = 1.0 / 32.0;  // a power of two: the sums of frame times are exact
        static constexpr uint32_t kAtlasWidth = 256;
        static constexpr uint32_t kAtlasHeight = 128;
        static constexpr size_t kBytesPerPixel = 4;
        /// The output is the scene's view, so a canvas unit and a scene unit are a pixel
        static constexpr float kOutputWidth = 1280.0f;
        static constexpr float kOutputHeight = 720.0f;
        /// The tweens that the Animate toggle does not stop: the looping clip of the Dissolve cell, and the coal's flicker of DemoShowcase, whose
        /// player starts when the manager activates that first scene and is not cancelled when the game shows DemoScene
        static constexpr size_t kClipTweens = 2;
        static constexpr const char* kBindingsNode = "Bindings";
        static constexpr const char* kBoardBindingsNode = "BoardBindings";

        static void SetUpTestSuite() {
            BECore::Tests::EngineEnvironment::EnsureCoreServices();
        }

        /// The demo's folder in the source tree. Not through `__FILE__`, which is relative to the build folder under a ccache base_dir
        static Path DemoRoot() {
            return Path(BagiContentRoots::kEngine) / "tools" / "demo";
        }

        /// @p sceneFile is the scene file to load, the demo's own when empty (a page of the guide runs its example folder through it).
        /// The game shows the catalog, `DemoScene`, unless the command line names another scene: `--catalog` is added to it, and TearDown() takes it away
        void LoadScene(const Path& sceneFile = Path()) {
            NameTheCatalog();
            _renderer = New<BECore::Tests::RecordingRenderer>();
            _renderer->width = kOutputWidth;
            _renderer->height = kOutputHeight;
            CoreManager::GetUIVars().Clear();
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            LoadSpriteLibrary(CoreManager::GetTextureLibrary());
            if (!_assetLayers.has_value()) {
                _assetLayers.emplace(CoreManager::GetFileSystem().GetMountLayers("assets"_intern));
            }
            ASSERT_TRUE(CoreManager::GetFileSystem().Mount("assets"_intern, DemoRoot() / "assets"));

            const Path file = sceneFile.Empty() ? DemoRoot() / "config" / "SceneConfig.xml" : sceneFile;
            XmlDocument document;
            ASSERT_TRUE(document.LoadFromFile(file)) << file.CStr();
            const NodeFileLoader loader = MakeDirectoryNodeLoader(file.Parent());
            SceneLoadFindings findings;
            _manager = LoadSceneManager(document.GetRoot(), loader, kSceneConfigName, &findings);
            ASSERT_TRUE(findings.expansionErrors.empty()) << findings.expansionErrors.front().c_str();
            ASSERT_TRUE(findings.errors.empty()) << file.CStr();
            ASSERT_TRUE(findings.warnings.empty()) << file.CStr();
            _manager->Initialize();
            BECore::Tests::EngineEnvironment::UseSceneManager(_manager);
            ASSERT_NO_FATAL_FAILURE(UseBindings());

            AppManager::GetInstance().Initialize();
            // BagiDemo's AppsConfig.xml names the default; the test environment mounts no config of the demo, and StressGame is registered too
            AppManager::GetInstance().SwitchTo(DemoNames::game);
            ASSERT_NE(AppManager::GetInstance().GetActive(), nullptr);
            ASSERT_EQ(AppManager::GetInstance().GetActive()->GetName(), DemoNames::game);
        }

        /// Adds `--catalog` to the command line of the case, which comes after a scene's own flag in the game's choice and so never overrides it
        void NameTheCatalog() {
            auto& commandLine = CoreManager::GetCommandLine();
            if (_argumentsBeforeTheCatalog.has_value()) {
                return;
            }
            const auto arguments = commandLine.GetArguments();
            _argumentsBeforeTheCatalog.emplace(arguments.begin(), arguments.end());
            Vector<String> withCatalog = *_argumentsBeforeTheCatalog;
            withCatalog.emplace_back(DemoNames::catalogFlag);
            commandLine.Set({withCatalog.data(), withCatalog.size()});
        }

        /// The `scenes` of the control state: the demo's own seven, then the stress rows this build offers in the order of the table, which is the order of the file
        static String ScenesText() {
            String text = R"("DemoShowcase","DemoScene","BoardScene","DemoPhysics","DemoPhysics3D","DemoMeadow","DemoTerrain")";
            for (const DemoStressScene& row : DemoStressNames::scenes) {
                if (IsOffered(row)) {
                    text += Format(R"(,"{}")", row.scene);
                }
            }
            return text;
        }

        /// Whether this build shows the stress scene of @p row (a scene that needs the RmlUi host is in the file of every build)
        static bool IsOffered(const DemoStressScene& row) {
            return DemoStressNames::IsOffered(PoolString::Intern(row.scene));
        }

        /// Gives the renderer a GPU device that records and the image decoder, so a 3D scene builds and draws; a case that wants a renderer with no 3D does not call it.
        /// The renderer is a new one at every LoadScene, so call it after that
        void GiveDevice() {
            _device = New<BECore::Tests::RecordingGpuDevice>();
            _renderer->SetGpuDevice(_device);
            _renderer->SetImageDecoder(&DecodePngOrJpegImage);
        }

        /// The bindings of the scene's nodes that have some, from the source folder: the test environment mounts no config of the demo
        void UseBindings() {
            UseBindingsOf(DemoNames::scene, kBindingsNode, DemoNames::bindingsConfig);
            UseBindingsOf(DemoBoardNames::scene, kBoardBindingsNode, DemoBoardNames::bindingsConfig);
        }

        /// Gives the BindingsComponent of the node @p nodeName, when the file has it in the scene @p sceneName, the document @p config
        void UseBindingsOf(PoolString sceneName, const char* nodeName, StringView config) {
            Scene* const scene = _manager->GetSceneByName(sceneName);
            SceneNode* node = scene ? BECore::Tests::FindNodeBelow(scene->GetRootNode(), nodeName) : nullptr;
            if (node == nullptr) {
                return;
            }
            XmlDeserializer deserializer;
            const Path file = DemoRoot() / "config" / Format("{}.xml", config);
            ASSERT_TRUE(deserializer.LoadFromFile(file)) << file.CStr();
            const auto linked = ReadBindings(deserializer, config);
            ASSERT_TRUE(linked.has_value()) << linked.error().front().c_str();
            BECore::Tests::Require(node->GetComponent<BindingsComponent>()).Use(*linked);
        }

        static void LoadSpriteLibrary(TextureLibrary& library) {
            XmlDeserializer deserializer;
            const Path file = DemoRoot() / "config" / "TextureLibrary.xml";
            ASSERT_TRUE(deserializer.LoadFromFile(file)) << file.CStr();
            library.Load(deserializer);
        }

        /// A sprite of the same name and source for each of the shipped library, so a face the library does not hold stays unknown
        void GiveTextures() {
            Vector<SpriteEntry> shipped;
            for (const SpriteEntry& entry : CoreManager::GetTextureLibrary().GetAll()) {
                shipped.push_back(entry);
            }
            for (const SpriteEntry& entry : shipped) {
                _sprites.push_back(MakeUnique<BECore::Tests::EvictProbeSprite>(entry.name.ToStringView(), entry.srcRect));
            }
        }

        void TearDown() override {
            if (_argumentsBeforeTheCatalog.has_value()) {
                CoreManager::GetCommandLine().Set({_argumentsBeforeTheCatalog->data(), _argumentsBeforeTheCatalog->size()});
                _argumentsBeforeTheCatalog.reset();
            }
            AppManager::GetInstance().Shutdown();
            BECore::Tests::EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            CoreManager::GetFontAtlasLibrary().Clear();
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetUIVars().Clear();
            XmlDeserializer empty;
            if (empty.LoadFromString("<root/>")) {
                CoreManager::GetTextureLibrary().Load(empty);
            }
            CoreManager::GetTime().Reset();
            _sprites.clear();
            _device.Reset();
            CoreManager::GetResourceManager().ClearCache();
            RestoreAssetLayers();
        }

        /// Puts the layers of "assets" back as they were before LoadScene() mounted the demo's over them
        void RestoreAssetLayers() {
            if (!_assetLayers.has_value()) {
                return;
            }
            FileSystem& files = CoreManager::GetFileSystem();
            files.Unmount("assets"_intern);
            for (const Path& layer : *_assetLayers) {
                EXPECT_TRUE(files.Mount("assets"_intern, layer)) << layer.CStr();
            }
            _assetLayers.reset();
        }

        /// One frame of the scene: the clock, the tweens, the update (the order of CoreManager::OnGameCycle)
        void Update() {
            CoreManager::GetTime().Advance(kFrame);
            CoreManager::GetTweens().Advance(CoreManager::GetTime().GetDeltaTime());
            _manager->UpdateAll();
        }

        void Run(int frames) {
            for (int i = 0; i < frames; ++i) {
                Update();
            }
        }

        void Draw() {
            _renderer->ClearCalls();
            _manager->DrawAll();
        }

        UICanvasComponent& Panel() const {
            return Component<UICanvasComponent>("Panel");
        }

        UIElement& Element(const char* name) const {
            return ElementOf(Panel(), name);
        }

        static UIElement& ElementOf(UICanvasComponent& canvas, const char* name) {
            UIElement* element = canvas.GetRoot().FindByName(PoolString::Intern(name));
            EXPECT_NE(element, nullptr) << "no element " << name << " on the canvas";
            return element ? *element : canvas.GetRoot();
        }

        /// A left click on the panel's element @p name, @p at of its width from the left, through UIInput as a mouse's; draws first, so the layout is current
        void Click(const char* name, float at = 0.5f) {
            ClickOn(Panel(), name, at);
        }

        /// `Click` on an element of @p canvas
        void ClickOn(UICanvasComponent& canvas, const char* name, float at = 0.5f) {
            Draw();
            const Rect& rect = ElementOf(canvas, name).rect;
            ASSERT_FALSE(rect.IsEmpty()) << name;
            const Rect target = canvas.GetLayout().GetResolved().transform.ToOutput(rect.x, rect.y, rect.w, rect.h);
            // Half a pixel inside the edges, so that `at` of 0 and 1 still hit the element
            const float x = std::clamp(target.x + target.w * at, target.x + 0.5f, target.x + target.w - 0.5f);
            const float y = target.y + target.h * 0.5f;
            BECore::Tests::PressLeftAt(x, y);
            CoreManager::GetUIInput().DispatchMouseButtonUp(BECore::Tests::Button(x, y, false));
        }

        /// The scene the game shows
        Scene& GetScene() const {
            return BECore::Tests::Require(_manager->GetActiveScene());
        }

        SceneNode& Node(StringView name) const {
            if (SceneNode* found = BECore::Tests::FindNodeBelow(GetScene().GetRootNode(), name)) {
                return *found;
            }
            ADD_FAILURE() << "no node " << String(name).c_str();
            return GetScene().GetRootNode();
        }

        /// The current state of the demo's one state machine, the tweens'; empty before its start
        PoolString TweensState() const {
            const auto& machines = Component<BindingsComponent>(kBindingsNode).MachineStates();
            return machines.size() == 1 ? machines.front().state : PoolString();
        }

        template <typename T>
        T& Component(StringView node) const {
            SCOPED_TRACE(String(node).c_str());
            return BECore::Tests::Require(Node(node).GetComponent<T>());
        }

        /// The command line from before LoadScene() added the catalog's flag
        Optional<Vector<String>> _argumentsBeforeTheCatalog;
        Optional<Vector<Path>> _assetLayers;
        IntrusivePtr<BECore::Tests::RecordingRenderer> _renderer;
        IntrusivePtr<BECore::Tests::RecordingGpuDevice> _device;
        IntrusivePtr<SceneManager> _manager;
        Vector<UniquePtr<BECore::Tests::EvictProbeSprite>> _sprites;
    };

}  // namespace BECore::Demo::Tests
