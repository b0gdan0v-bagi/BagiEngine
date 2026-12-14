#include <BECore/Bindings/BindingsComponent.h>
#include <BECore/Bindings/BindingsLibrary.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/UI/UICanvasComponent.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/UIInputEvents.h>
#include <Games/GameManager.h>
#include <LuauHost/ScriptComponent.h>
#include <Player/ProjectGame.h>
#include <gtest/gtest.h>

namespace BECore::Player::Tests {

    namespace {

        /// The player and its sample project as the source tree holds them, on a RecordingRenderer: the test environment mounts the engine's content only
        class ProjectGameTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                BECore::Tests::EngineEnvironment::EnsureCoreServices();
            }

            static Path PlayerConfig() {
                return Path(BagiContentRoots::kEngine) / "tools" / "player" / "config";
            }

            static Path SampleFolder() {
                return Path(BagiContentRoots::kEngine) / "tools" / "player" / "projects" / "sample";
            }

            /// Loads the SceneConfig.xml of the folder @p config into _manager; any finding fails the case
            void LoadScenes(const Path& config) {
                _renderer = New<BECore::Tests::RecordingRenderer>();
                CoreManager::GetRendererManager().SetRenderer(_renderer);

                XmlDocument document;
                ASSERT_TRUE(document.LoadFromFile(config / "SceneConfig.xml")) << config.CStr();
                SceneLoadFindings findings;
                _manager = LoadSceneManager(document.GetRoot(), MakeDirectoryNodeLoader(config), kSceneConfigName, &findings);
                ASSERT_TRUE(findings.expansionErrors.empty()) << findings.expansionErrors.front().c_str();
                ASSERT_TRUE(findings.errors.empty()) << config.CStr();
                ASSERT_TRUE(findings.warnings.empty()) << config.CStr();
                _manager->Initialize();
                BECore::Tests::EngineEnvironment::UseSceneManager(_manager);
            }

            /// The sample running as BagiPlayer runs it: its assets over the engine's, its scenes and bindings, the game standing for its manifest, the start scene shown
            void PlaySample() {
                _engineAssets = CoreManager::GetFileSystem().GetMountLayers(MountPoints::assets);
                ASSERT_TRUE(CoreManager::GetFileSystem().Mount(MountPoints::assets, SampleFolder() / "assets"));
                ASSERT_NO_FATAL_FAILURE(LoadScenes(SampleFolder() / "config"));
                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromFile(SampleFolder() / "config" / "SampleBindings.xml"));
                const auto linked = ReadBindings(deserializer, "SampleBindings");
                ASSERT_TRUE(linked.has_value()) << linked.error().front().c_str();
                for (const PoolString scene : Array<PoolString, 2>{"Menu"_intern, "Level"_intern}) {
                    Scene& found = BECore::Tests::Require(_manager->GetSceneByName(scene));
                    SceneNode& node = BECore::Tests::Require(BECore::Tests::FindNodeBelow(found.GetRootNode(), "Bindings"));
                    BECore::Tests::Require(node.GetComponent<BindingsComponent>()).Use(*linked);
                }

                GameManager::GetInstance().Initialize();
                const auto manifest = ReadProjectManifest(SampleFolder());
                ASSERT_TRUE(manifest.has_value()) << manifest.error().c_str();
                Game().UseManifest(*manifest);
                Game().Reset();
            }

            void TearDown() override {
                GameManager::GetInstance().Shutdown();
                BECore::Tests::EngineEnvironment::UseSceneManager({});
                _manager.Reset();
                CoreManager::GetFontAtlasLibrary().Clear();
                CoreManager::GetRendererManager().SetRenderer({});
                CoreManager::GetResourceManager().ClearCache();
                if (!_engineAssets.empty()) {
                    CoreManager::GetFileSystem().Unmount(MountPoints::assets);
                    for (const Path& layer : _engineAssets) {
                        EXPECT_TRUE(CoreManager::GetFileSystem().Mount(MountPoints::assets, layer));
                    }
                }
            }

            static ProjectGame& Game() {
                IGame* const active = GameManager::GetInstance().GetActive();
                return BECore::Tests::Require(active ? active->Cast<ProjectGame>() : nullptr);
            }

            PoolString ShownScene() const {
                return BECore::Tests::Require(_manager->GetActiveScene()).GetName();
            }

            /// A left click in the middle of the element @p name of the canvas of the node `Screen`, through UIInput as a mouse's
            void Click(StringView name) {
                _manager->DrawAll();  // the layout of a scene just shown
                UICanvasComponent& canvas = BECore::Tests::Require(Node("Screen").GetComponent<UICanvasComponent>());
                const Rect& rect = BECore::Tests::Require(canvas.GetRoot().FindByName(PoolString::Intern(name))).rect;
                const Rect target = canvas.GetLayout().GetResolved().transform.ToOutput(rect.x, rect.y, rect.w, rect.h);
                const float x = target.x + target.w * 0.5f;
                const float y = target.y + target.h * 0.5f;
                BECore::Tests::PressLeftAt(x, y);
                CoreManager::GetUIInput().DispatchMouseButtonUp(BECore::Tests::Button(x, y, false));
            }

            /// The node @p name of the shown scene
            SceneNode& Node(StringView name) const {
                Scene& scene = BECore::Tests::Require(_manager->GetActiveScene());
                return BECore::Tests::Require(BECore::Tests::FindNodeBelow(scene.GetRootNode(), name));
            }

            Vector<Path> _engineAssets;
            IntrusivePtr<BECore::Tests::RecordingRenderer> _renderer;
            IntrusivePtr<SceneManager> _manager;
        };

    }  // namespace

    TEST_F(ProjectGameTest, WithoutAProjectItIsThePlayerAndWithAManifestItIsTheProject) {
        const IntrusivePtr<ProjectGame> game = New<ProjectGame>();
        EXPECT_EQ(game->GetName(), "Player"_intern);
        EXPECT_EQ(game->GetSceneName(), "NoProject"_intern);

        const auto manifest = ReadProjectManifest(SampleFolder());
        ASSERT_TRUE(manifest.has_value()) << manifest.error().c_str();
        game->UseManifest(*manifest);

        EXPECT_EQ(game->GetName(), "Sample"_intern);
        EXPECT_EQ(game->GetSceneName(), "Menu"_intern);
    }

    TEST_F(ProjectGameTest, TheSceneShownWithoutAProjectLoads) {
        ASSERT_NO_FATAL_FAILURE(LoadScenes(PlayerConfig()));

        EXPECT_NE(_manager->GetSceneByName("NoProject"_intern), nullptr);
    }

    TEST_F(ProjectGameTest, TheBindingsOfTheSampleNameWhatExists) {
        const Vector<String> problems = CheckBindingsFolder(SampleFolder() / "config");

        EXPECT_TRUE(problems.empty()) << problems.front().c_str();
    }

    TEST_F(ProjectGameTest, TheButtonsOfTheSampleSwitchItsScenes) {
        ASSERT_NO_FATAL_FAILURE(PlaySample());
        ASSERT_EQ(ShownScene(), "Menu"_intern);

        Click("Play");
        EXPECT_EQ(ShownScene(), "Level"_intern);

        Click("Back");
        EXPECT_EQ(ShownScene(), "Menu"_intern);
    }

    TEST_F(ProjectGameTest, TheScriptOfTheSampleLiftsTheFlagAndItsLastStepEndsTheRound) {
        ASSERT_NO_FATAL_FAILURE(PlaySample());
        Click("Play");
        _manager->UpdateAll();  // the script starts at the first update
        SceneNode& flag = Node("Flag");
        const ScriptComponent& script = BECore::Tests::Require(flag.GetComponent<ScriptComponent>());
        const TransformComponent& place = BECore::Tests::Require(flag.GetComponent<TransformComponent>());
        const float home = place.GetPosition2D().y;

        Click("Score");
        EXPECT_EQ(script._error, "");
        EXPECT_LT(place.GetPosition2D().y, home);

        Click("Score");
        EXPECT_EQ(ShownScene(), "Level"_intern);
        Click("Score");

        EXPECT_EQ(script._error, "");
        EXPECT_EQ(ShownScene(), "Menu"_intern);
        EXPECT_EQ(place.GetPosition2D().y, home);
    }

    TEST_F(ProjectGameTest, AnUnknownSceneNameKeepsTheScene) {
        ASSERT_NO_FATAL_FAILURE(PlaySample());

        Game().ShowScene("Nowhere"_intern);
        Game().ShowSceneNamed("Nowhere else");

        EXPECT_EQ(ShownScene(), "Menu"_intern);
        EXPECT_FALSE(PoolString::Find(StringView("Nowhere else")).has_value()) << "a client's text must not grow the pool";
    }

    TEST_F(ProjectGameTest, AControlClientNamesTheSceneAsText) {
        ASSERT_NO_FATAL_FAILURE(PlaySample());

        Game().ShowSceneNamed("Level");

        EXPECT_EQ(ShownScene(), "Level"_intern);
    }

}  // namespace BECore::Player::Tests
