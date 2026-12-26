#include <Apps/AppManager.h>
#include <BECore/Bindings/BindingsComponent.h>
#include <BECore/Bindings/BindingsLibrary.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/FileSystem/ProjectTemplates.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UITextComponent.h>
#include <BECore/UI/UIVars.h>
#include <Common/ContentFilesCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TestFiles.h>
#include <Common/UIInputEvents.h>
#include <Common/UILayoutMatrix.h>
#include <LuauHost/ScriptComponent.h>
#include <Player/ProjectGame.h>
#include <gtest/gtest.h>

namespace BECore::Player::Tests {

    namespace {

        constexpr float kStep = 1.0f / 64.0f;  // the game time of a frame a case runs
        constexpr int kRoundFrames = 4000;     // more than any round of a template takes

        /// The player, its sample project and its templates as the source tree holds them, on a RecordingRenderer: the test environment mounts the engine's content only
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

            static Path TemplatesFolder() {
                return Path(BagiContentRoots::kEngine) / "tools" / "player" / "templates";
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

            /// A project running as BagiPlayer runs it: its assets over the engine's, its scenes, the bindings document @p bindings on the node `Bindings` of each of @p scenes, the game
            /// standing for its manifest, the start scene shown and the run started on it
            void Play(const Path& project, StringView bindings, Span<const PoolString> scenes) {
                if (BECore::Tests::IsFolder(project / "assets")) {
                    _engineAssets = CoreManager::GetFileSystem().GetMountLayers(MountPoints::assets);
                    ASSERT_TRUE(CoreManager::GetFileSystem().Mount(MountPoints::assets, project / "assets"));
                }
                ASSERT_NO_FATAL_FAILURE(LoadScenes(project / "config"));
                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromFile(project / "config" / Format("{}.xml", bindings)));
                const auto linked = ReadBindings(deserializer, bindings);
                ASSERT_TRUE(linked.has_value()) << linked.error().front().c_str();
                for (const PoolString scene : scenes) {
                    Scene& found = BECore::Tests::Require(_manager->GetSceneByName(scene));
                    SceneNode& node = BECore::Tests::Require(BECore::Tests::FindNodeBelow(found.GetRootNode(), "Bindings"));
                    BECore::Tests::Require(node.GetComponent<BindingsComponent>()).Use(*linked);
                }

                AppManager::GetInstance().Initialize();
                const auto manifest = ReadProjectManifest(project);
                ASSERT_TRUE(manifest.has_value()) << manifest.error().c_str();
                Game().UseManifest(*manifest);
                // Initialize() started the game before it knew the project
                Game().ShowScene(Game().GetSceneName());
                Game().Start();
            }

            void PlaySample() {
                Play(SampleFolder(), "SampleBindings", Array<PoolString, 2>{"Menu"_intern, "Level"_intern});
            }

            /// The template @p id, played: its one scene `Main`, after the frame that starts its script
            void PlayTemplate(StringView id) {
                Play(TemplatesFolder() / id, "AppBindings", Array<PoolString, 1>{"Main"_intern});
                Frames(1);
            }

            void Frames(int count) {
                for (int frame = 0; frame < count; ++frame) {
                    CoreManager::GetTime().Advance(kStep);
                    _manager->UpdateAll();
                }
            }

            /// The element @p name of the canvas of the node `Screen`
            UIElement& Element(StringView name) const {
                UICanvasComponent& canvas = BECore::Tests::Require(Node("Screen").GetComponent<UICanvasComponent>());
                return BECore::Tests::Require(canvas.GetRoot().FindByName(PoolString::Intern(name)));
            }

            StringView TextOf(StringView element) const {
                return BECore::Tests::Require(Element(element).GetComponent<UITextComponent>()).text;
            }

            /// What stopped the script of the node `Screen`, empty while it runs
            StringView ScriptError() const {
                return BECore::Tests::Require(Node("Screen").GetComponent<ScriptComponent>())._error;
            }

            /// The middle of the node @p name, across
            float MiddleOf(StringView name) const {
                SceneNode& node = Node(name);
                const float left = BECore::Tests::Require(node.GetComponent<TransformComponent>()).GetPosition2D().x;
                return left + BECore::Tests::Require(node.GetComponent<RectComponent>()).GetSize().x * 0.5f;
            }

            /// How many drops of `rain-barrel` are in the air; @p lowest becomes the one nearest to the ground
            int FallingDrops(StringView& lowest) const {
                int falling = 0;
                float depth = 0.0f;
                for (const StringView name : Array<StringView, 4>{"Drop1", "Drop2", "Drop3", "Drop4"}) {
                    SceneNode& drop = Node(name);
                    if (BECore::Tests::Require(drop.GetComponent<QuadRendererComponent>())._color.a == 0) {
                        continue;
                    }
                    const float y = BECore::Tests::Require(drop.GetComponent<TransformComponent>()).GetPosition2D().y;
                    if (falling++ == 0 || y > depth) {
                        depth = y;
                        lowest = name;
                    }
                }
                return falling;
            }

            /// One press of Left or Right of `rain-barrel` towards the drop that lands next, when the barrel is not under it
            void SteerUnderTheNextDrop() {
                StringView next;
                if (FallingDrops(next) == 0) {
                    return;
                }
                const float off = MiddleOf(next) - MiddleOf("Barrel");
                if (std::abs(off) > 1.0f) {
                    Click(off < 0.0f ? "Left" : "Right");
                }
            }

            /// The number of the lit bell of `echo-bells`, 0 when none is
            int LitBell() const {
                for (int bell = 1; bell <= 4; ++bell) {
                    if (BECore::Tests::At(Element(Format("Bell{}", bell)).children, 0)->style.visible) {
                        return bell;
                    }
                }
                return 0;
            }

            /// Runs frames while `echo-bells` plays its round, and answers the bells that lit up in turn
            Vector<int> ListenToTheBells() {
                Vector<int> heard;
                int lit = LitBell();  // a pressed bell may still be lit, which is no part of the round
                for (int frame = 0; frame < kRoundFrames && TextOf("Status") != "Your turn"; ++frame) {
                    Frames(1);
                    const int now = LitBell();
                    if (now != 0 && now != lit) {
                        heard.push_back(now);
                    }
                    lit = now;
                }
                return heard;
            }

            void TearDown() override {
                CoreManager::GetPlaySession().Stop();
                AppManager::GetInstance().Shutdown();
                CoreManager::GetPlaySession().Reset();
                CoreManager::GetSceneEditHistory().Clear();
                BECore::Tests::EngineEnvironment::UseSceneManager({});
                _manager.Reset();
                CoreManager::GetFontAtlasLibrary().Clear();
                CoreManager::GetRendererManager().SetRenderer({});
                CoreManager::GetResourceManager().ClearCache();
                CoreManager::GetTime().Reset();
                if (!_engineAssets.empty()) {
                    CoreManager::GetFileSystem().Unmount(MountPoints::assets);
                    for (const Path& layer : _engineAssets) {
                        EXPECT_TRUE(CoreManager::GetFileSystem().Mount(MountPoints::assets, layer));
                    }
                }
            }

            static ProjectGame& Game() {
                IApp* const active = AppManager::GetInstance().GetActive();
                return BECore::Tests::Require(active ? active->Cast<ProjectGame>() : nullptr);
            }

            PoolString ShownScene() const {
                return BECore::Tests::Require(_manager->GetActiveScene()).GetName();
            }

            /// A left click in the middle of the element @p name of the canvas of the node `Screen`, through UIInput as a mouse's
            void Click(StringView name) {
                _manager->DrawAll();  // the layout of a scene just shown
                const UICanvasComponent& canvas = BECore::Tests::Require(Node("Screen").GetComponent<UICanvasComponent>());
                const Rect& rect = Element(name).rect;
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

    TEST_F(ProjectGameTest, EveryTemplateIsAProjectThatLoadsCleanAndFitsEveryScreen) {
        const Vector<ProjectTemplate> templates = ListProjectTemplates(TemplatesFolder());
        ASSERT_FALSE(templates.empty());

        for (const ProjectTemplate& shipped : templates) {
            SCOPED_TRACE(shipped.id.CStr());
            const auto manifest = ReadProjectManifest(shipped.folder);
            ASSERT_TRUE(manifest.has_value()) << manifest.error().c_str();
            EXPECT_EQ(manifest->_contentVersion, Optional<uint32_t>(kContentVersion));
            EXPECT_FALSE(shipped.description.empty());
            BECore::Tests::ExpectContentFilesAtCurrentVersion(shipped.folder / "config");
            const Vector<String> problems = CheckBindingsFolder(shipped.folder / "config");
            EXPECT_TRUE(problems.empty()) << problems.front().c_str();

            ASSERT_NO_FATAL_FAILURE(LoadScenes(shipped.folder / "config"));
            _manager->DrawAll();  // the canvas takes its settings from the component
            Scene& scene = BECore::Tests::Require(_manager->GetSceneByName(manifest->_startScene));
            SceneNode& screen = BECore::Tests::Require(BECore::Tests::FindNodeBelow(scene.GetRootNode(), "Screen"));
            UICanvasComponent& canvas = BECore::Tests::Require(screen.GetComponent<UICanvasComponent>());
            const auto failures = BECore::Tests::ValidateOnMatrix(canvas.GetLayout(), {}, {}, BECore::Tests::UIMatrixViews{1280.0f, 720.0f, {}});
            EXPECT_TRUE(failures.empty()) << BECore::Tests::DescribeMatrixFailures(failures).c_str();
        }
    }

    TEST_F(ProjectGameTest, TheLanternsAreLitByTheirButtonsAndAllFiveWin) {
        ASSERT_NO_FATAL_FAILURE(PlayTemplate("lanterns"));
        const auto lit = [this] {
            String lights;
            for (const char* name : {"Lantern1", "Lantern2", "Lantern3", "Lantern4", "Lantern5"}) {
                lights += BECore::Tests::At(Element(name).children, 0)->style.visible ? '*' : '.';
            }
            return lights;
        };
        const String start = lit();

        Click("Press1");
        Click("Press3");

        EXPECT_EQ(ScriptError(), "");
        EXPECT_EQ(lit(), "*****");
        EXPECT_EQ(TextOf("Status"), "All five are lit, in 2 moves!");

        Click("Press2");
        EXPECT_EQ(lit(), "*****") << "a won puzzle takes no more presses";

        Click("Restart");
        EXPECT_EQ(lit(), start);
        EXPECT_EQ(ScriptError(), "");
    }

    TEST_F(ProjectGameTest, TheBarrelSteeredUnderTheDropsFillsUp) {
        ASSERT_NO_FATAL_FAILURE(PlayTemplate("rain-barrel"));

        for (int frame = 0; frame < kRoundFrames && TextOf("Status").empty(); ++frame) {
            Frames(1);
            SteerUnderTheNextDrop();
        }

        EXPECT_EQ(ScriptError(), "");
        EXPECT_EQ(TextOf("Caught"), "Caught 10 / 10");
        EXPECT_EQ(TextOf("Status"), "The barrel is full. You win!");
    }

    TEST_F(ProjectGameTest, ABarrelLeftAloneLosesAndRestartsEmpty) {
        ASSERT_NO_FATAL_FAILURE(PlayTemplate("rain-barrel"));

        for (int frame = 0; frame < kRoundFrames && TextOf("Status").empty(); ++frame) {
            Frames(1);
        }

        EXPECT_EQ(TextOf("Missed"), "Missed 3 / 3");
        EXPECT_EQ(TextOf("Status"), "The rain got away. Try again!");
        StringView drop;
        EXPECT_EQ(FallingDrops(drop), 0);

        Click("Restart");
        EXPECT_EQ(TextOf("Caught"), "Caught 0 / 10");
        EXPECT_EQ(TextOf("Missed"), "Missed 0 / 3");
        EXPECT_EQ(TextOf("Status"), "");
        EXPECT_EQ(ScriptError(), "");
    }

    TEST_F(ProjectGameTest, EveryRoundOfTheBellsEchoedWins) {
        ASSERT_NO_FATAL_FAILURE(PlayTemplate("echo-bells"));
        Click("Start");

        for (size_t round = 1; round <= 6; ++round) {
            const Vector<int> heard = ListenToTheBells();
            ASSERT_EQ(heard.size(), round) << ScriptError().data();
            for (const int bell : heard) {
                Click(Format("Bell{}", bell));
            }
        }

        EXPECT_EQ(ScriptError(), "");
        EXPECT_EQ(TextOf("Status"), "You echoed all 6 bells. You win!");
    }

    TEST_F(ProjectGameTest, AWrongBellEndsTheGameUntilStart) {
        ASSERT_NO_FATAL_FAILURE(PlayTemplate("echo-bells"));
        Click("Start");
        const Vector<int> heard = ListenToTheBells();
        ASSERT_EQ(heard.size(), 1u);

        Click(Format("Bell{}", heard.front() % 4 + 1));
        EXPECT_EQ(TextOf("Status"), "Wrong bell. Press Start to try again.");
        Click(Format("Bell{}", heard.front()));
        EXPECT_EQ(TextOf("Status"), "Wrong bell. Press Start to try again.");

        Click("Start");
        EXPECT_EQ(ListenToTheBells(), heard);
        EXPECT_EQ(ScriptError(), "");
    }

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

    TEST_F(ProjectGameTest, APlayFromTheEditorRunsTheOpenSceneAndAStopStaysOnIt) {
        ASSERT_NO_FATAL_FAILURE(PlaySample());
        PlaySession& session = CoreManager::GetPlaySession();
        session.BeginEditing();
        AppManager::GetInstance().StopPlay();  // the editor's session: no game runs while the scenes are edited
        _manager->SetActiveScene("Level"_intern);

        session.Play(true);
        EXPECT_EQ(ShownScene(), "Level"_intern);
        EXPECT_NE(AppManager::GetInstance().GetActive(), nullptr);

        session.Stop();
        EXPECT_EQ(ShownScene(), "Level"_intern);
        EXPECT_EQ(AppManager::GetInstance().GetActive(), nullptr);
    }

    TEST_F(ProjectGameTest, AResetBringsBackTheScenesTheRunStartedOn) {
        ASSERT_NO_FATAL_FAILURE(PlaySample());
        Click("Play");
        const auto floorX = [this] { return BECore::Tests::Require(Node("Floor").GetComponent<TransformComponent>()).GetPosition2D().x; };
        const float home = floorX();
        BECore::Tests::Require(Node("Floor").GetComponent<TransformComponent>()).SetPosition2D({home + 100.0f, 0.0f});
        CoreManager::GetUIVars().Set("score"_intern, "7");

        AppManager::GetInstance().ResetActive();

        EXPECT_EQ(ShownScene(), "Menu"_intern);
        EXPECT_FALSE(CoreManager::GetUIVars().Has("score"_intern));
        Game().ShowScene("Level"_intern);
        EXPECT_EQ(floorX(), home);
    }

    TEST_F(ProjectGameTest, AResetStartsTheScriptOver) {
        ASSERT_NO_FATAL_FAILURE(PlayTemplate("echo-bells"));
        const String start(TextOf("Status"));
        Click("Start");
        const Vector<int> heard = ListenToTheBells();
        ASSERT_EQ(heard.size(), 1u);
        Click(Format("Bell{}", heard.front()));
        ASSERT_EQ(ListenToTheBells().size(), 2u);

        AppManager::GetInstance().ResetActive();
        Frames(1);

        EXPECT_EQ(TextOf("Status"), StringView(start));
        Click("Start");
        EXPECT_EQ(ListenToTheBells(), heard);
        EXPECT_EQ(ScriptError(), "");
    }

    TEST_F(ProjectGameTest, AResetInAPlayOfTheEditorGoesBackToTheOpenSceneAsPlayFoundItAndStopStillDoes) {
        ASSERT_NO_FATAL_FAILURE(PlaySample());
        PlaySession& session = CoreManager::GetPlaySession();
        session.BeginEditing();
        AppManager::GetInstance().StopPlay();
        _manager->SetActiveScene("Level"_intern);
        const auto floor = [this]() -> TransformComponent& { return BECore::Tests::Require(Node("Floor").GetComponent<TransformComponent>()); };
        const float unsaved = floor().GetPosition2D().x + 10.0f;
        floor().SetPosition2D({unsaved, 0.0f});

        session.Play(true);
        floor().SetPosition2D({unsaved + 100.0f, 0.0f});
        Game().ShowScene("Menu"_intern);
        AppManager::GetInstance().ResetActive();

        EXPECT_EQ(session.GetState(), PlayState::Play);
        EXPECT_EQ(ShownScene(), "Level"_intern);
        EXPECT_EQ(floor().GetPosition2D().x, unsaved);

        floor().SetPosition2D({unsaved + 100.0f, 0.0f});
        session.Stop();

        EXPECT_EQ(ShownScene(), "Level"_intern);
        EXPECT_EQ(floor().GetPosition2D().x, unsaved);
    }

    TEST_F(ProjectGameTest, AControlClientNamesTheSceneAsText) {
        ASSERT_NO_FATAL_FAILURE(PlaySample());

        Game().ShowSceneNamed("Level");

        EXPECT_EQ(ShownScene(), "Level"_intern);
    }

}  // namespace BECore::Player::Tests
