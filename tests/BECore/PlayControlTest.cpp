// The control methods that start and stop the game and set the speed of the clock (Control/PlayControl), over the services `status` and the save read.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/PlayControl.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Save/ScriptStore.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneSaveControl.h>
#include <BECore/Time/PlayPause.h>
#include <BECore/Time/Time.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kSceneConfig = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>
  <node name="A"><components><component type="TransformComponent" x="1"/></components></node>
</nodes></scene></scenes></SceneManager>)";

        struct CountingHost : IPlayHost {
            void StartPlay() override {
                ++starts;
            }

            void StopPlay() override {
                ++stops;
            }

            int32_t starts = 0;
            int32_t stops = 0;
        };

        class PlayControlTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _folder = TestTempDirectory("BagiEnginePlayControlTest");
                RemoveDirectory(_folder);
                WriteFile(ConfigFile(), kSceneConfig);
                _fileSystem.AddContentRoot(_folder / "root");
                _fileSystem.Initialize();
                _configs.Initialize();
                _scenes = LoadSceneManager(_configs.GetConfig(ConfigNames::scene), MakeFileSystemNodeLoader(_fileSystem));
                _scenes->Initialize();
                EngineEnvironment::UseSceneManager(_scenes);

                _service.SetPause(&CoreManager::GetPause());
                RegisterControlBuiltins(_service);
                RegisterPlayControl(_service, Session(), CoreManager::GetTime(), [this] { return _runMode; }, [this] { return CollectUnsavedAppDocuments(_documents); });
                RegisterSceneSaveControl(_service, [this] { return _scenes->GetActiveScene(); }, [this] { return &_configs; });
                Session().SetHost(&_host);
                Session().BeginEditing();

                auto store = MakeUnique<ScriptStore>();
                store->SetLocationResolver([saves = _folder / "saves"] { return ScriptStoreLocation{saves, "scripts"}; });
                _engineStore = EngineEnvironment::UseScriptStore(std::move(store));
            }

            void TearDown() override {
                Session().Reset();
                EngineEnvironment::UseScriptStore(std::move(_engineStore));
                CoreManager::GetPause().SetPaused(false);
                CoreManager::GetTime().Reset();
                EngineEnvironment::UseSceneManager({});
                _scenes.Reset();
                RemoveDirectory(_folder);
            }

            static PlaySession& Session() {
                return CoreManager::GetPlaySession();
            }

            Path ConfigFile() const {
                return _folder / "root" / "config" / "SceneConfig.xml";
            }

            ControlReply Call(StringView method, StringView params = {}) {
                return CallControlText(_service, ++_lastId, method, params);
            }

            /// The `playState` of the answer, or the error code of a refusal
            String StateAfter(StringView method) {
                const ControlReply reply = Call(method);
                return reply.IsOk() ? StringOf(reply.Result(), "playState") : String(reply.ErrorCode());
            }

            Path _folder;
            UniquePtr<ScriptStore> _engineStore;
            FileSystem _fileSystem;
            ConfigManager _configs{_fileSystem};
            IntrusivePtr<SceneManager> _scenes;
            ControlService _service;
            CountingHost _host;
            EditorDocuments _documents;
            RunMode _runMode = RunMode::Editor;
            int64_t _lastId = 0;
        };

    }  // namespace

    TEST_F(PlayControlTest, PlayNamesTheUnsavedDocumentsOfTheAppButNotTheScene) {
        const EditorDocumentsHandle handle = _documents.Add([](Vector<EditorDocumentState>& out) {
            out.push_back({.id = "config:App", .kind = EditorDocumentKind::Config, .dirty = true, .path = "config/App.xml"});
            out.push_back({.id = "config:Saved", .kind = EditorDocumentKind::Config, .dirty = false, .path = "config/Saved.xml"});
            out.push_back({.id = "config:WidgetsConfig", .kind = EditorDocumentKind::Config, .dirty = true, .path = "config/WidgetsConfig.xml"});
            out.push_back({.id = "scene:Main", .kind = EditorDocumentKind::Scene, .dirty = true, .path = "config/SceneConfig.xml"});
        });

        EXPECT_EQ(Call("play").Result().Raw(), StringView(R"({"paused":false,"playState":"Play","testValues":true,"unsaved":["config:App"]})"));
        EXPECT_EQ(Call("stop").Result().Raw(), StringView(R"({"playState":"Edit"})"));
    }

    TEST_F(PlayControlTest, PlayAndStopActAtOnceAndARepeatIsOk) {
        EXPECT_EQ(StateAfter("status"), "Edit");

        const ControlReply played = Call("play");

        ASSERT_TRUE(played.IsOk()) << played.ErrorMessage().c_str();
        EXPECT_EQ(played.Result().Raw(), StringView(R"({"paused":false,"playState":"Play","testValues":true})"));
        EXPECT_EQ(StateAfter("status"), "Play");
        EXPECT_EQ(StateAfter("play"), "Play");
        EXPECT_EQ(_host.starts, 1);

        EXPECT_EQ(StateAfter("stop"), "Edit");
        EXPECT_EQ(StateAfter("status"), "Edit");
        EXPECT_EQ(StateAfter("stop"), "Edit");
        EXPECT_EQ(_host.stops, 1);
    }

    TEST_F(PlayControlTest, AStopOfAPlayWithNothingToGoBackToStaysPlaying) {
        Session().Reset();

        EXPECT_EQ(StateAfter("stop"), "Play");
    }

    TEST_F(PlayControlTest, ThePlayModeHasNothingToPlayOrStop) {
        _runMode = RunMode::Play;

        EXPECT_EQ(StateAfter("play"), "not_editor");
        EXPECT_EQ(Session().GetState(), PlayState::Edit);

        Session().Play(false);
        EXPECT_EQ(StateAfter("stop"), "not_editor");
        EXPECT_EQ(Session().GetState(), PlayState::Play);
    }

    TEST_F(PlayControlTest, APlayOfAClientNeverChangesThePersonsValues) {
        ScriptStore& store = CoreManager::GetScriptStore();
        ASSERT_TRUE(store.Set("best", 7.0).has_value());
        store.Flush(WriteDurability::Flushed);
        const Path personsFile = _folder / "saves" / "scripts.save";
        const String persons = ReadFile(personsFile);

        ASSERT_EQ(StateAfter("play"), "Play");
        EXPECT_EQ(store.Get("best"), nullptr);
        ASSERT_TRUE(store.Set("best", 100.0).has_value());
        store.Flush(WriteDurability::Flushed);
        store.Clear();
        ASSERT_EQ(StateAfter("stop"), "Edit");
        store.Flush(WriteDurability::Synced);

        EXPECT_EQ(ReadFile(personsFile), persons);
        const ScriptStoreValue* best = store.Get("best");
        ASSERT_NE(best, nullptr);
        EXPECT_EQ(*best, ScriptStoreValue(7.0));
    }

    TEST_F(PlayControlTest, APlayOfThePersonAlreadyRunningKeepsItsValues) {
        Session().Play(true);

        const ControlReply played = Call("play");

        EXPECT_EQ(played.Result().Raw(), StringView(R"({"paused":false,"playState":"Play","testValues":false})"));
        EXPECT_EQ(CoreManager::GetScriptStore().GetSide(), ScriptStoreSide::Person);
    }

    TEST_F(PlayControlTest, ThePausedParamOfPlayHoldsAndReleasesAStoppedOrAPlayingApp) {
        const auto pausedAfter = [this](StringView params) {
            const ControlReply reply = Call("play", params);
            EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
            const Optional<bool> paused = BoolOf(reply.Result(), "paused");
            EXPECT_EQ(paused, CoreManager::GetPause().IsPaused()) << String(params).c_str();
            return paused;
        };

        EXPECT_EQ(pausedAfter(R"({"paused":true})"), true);
        EXPECT_EQ(pausedAfter("{}"), true) << "a play without the param leaves the pause";
        EXPECT_EQ(pausedAfter(R"({"paused":false})"), false);
        EXPECT_EQ(pausedAfter(R"({"paused":true})"), true);
        EXPECT_EQ(pausedAfter(R"({"paused":null})"), true) << "null leaves the pause, as no param does";
        EXPECT_EQ(_host.starts, 1);

        ASSERT_EQ(StateAfter("stop"), "Edit");
        for (const char* const params : {R"({"paused":1})", R"({"paused":"true"})"}) {
            EXPECT_EQ(Call("play", params).ErrorCode(), "invalid_params") << params;
        }
        EXPECT_EQ(Session().GetState(), PlayState::Edit);
    }

    TEST_F(PlayControlTest, APlayCannotReleaseTheManualClockAndStartsNothingThen) {
        _service.SetManualClock(true);
        CoreManager::GetPause().SetPaused(true);

        EXPECT_EQ(Call("play", R"({"paused":false})").ErrorCode(), "manual_clock");

        EXPECT_EQ(Session().GetState(), PlayState::Edit);
        EXPECT_EQ(_host.starts, 0);
        EXPECT_TRUE(Call("play", R"({"paused":true})").IsOk());
        EXPECT_EQ(_host.starts, 1);
    }

    TEST_F(PlayControlTest, ASceneCannotBeSavedDuringAPlayItStarted) {
        ASSERT_EQ(StateAfter("play"), "Play");

        const ControlReply refused = Call("scene_save");

        EXPECT_EQ(refused.ErrorCode(), "save_failed");
        EXPECT_NE(refused.ErrorMessage().find("Stop"), String::npos) << refused.ErrorMessage().c_str();
        EXPECT_EQ(ReadFile(ConfigFile()), String(kSceneConfig));

        ASSERT_EQ(StateAfter("stop"), "Edit");
        EXPECT_TRUE(Call("scene_save").IsOk());
    }

    TEST_F(PlayControlTest, TheTimeScaleIsSetWithinItsRangeAndShownByStatus) {
        const ControlReply set = Call("set_time_scale", R"({"scale":0.5})");

        ASSERT_TRUE(set.IsOk()) << set.ErrorMessage().c_str();
        EXPECT_EQ(set.Result().Raw(), StringView(R"({"timeScale":0.5})"));
        EXPECT_EQ(NumberOf(Call("status").Result(), "timeScale"), 0.5);
        EXPECT_TRUE(Call("set_time_scale", Format(R"({{"scale":{}}})", Time::kMinTimeScale)).IsOk());
        EXPECT_TRUE(Call("set_time_scale", Format(R"({{"scale":{}}})", Time::kMaxTimeScale)).IsOk());

        for (const char* const params : {R"({"scale":0})", R"({"scale":-1})", R"({"scale":8.5})", R"({"scale":1e999})", R"({"scale":"2"})", R"({"scale":null})", "{}"}) {
            EXPECT_EQ(Call("set_time_scale", params).ErrorCode(), "invalid_params") << params;
        }
        EXPECT_EQ(CoreManager::GetTime().GetTimeScale(), Time::kMaxTimeScale);
    }

    TEST_F(PlayControlTest, TheManualClockTakesNoTimeScale) {
        _service.SetManualClock(true);

        EXPECT_EQ(Call("set_time_scale", R"({"scale":2})").ErrorCode(), "manual_clock");
        EXPECT_EQ(CoreManager::GetTime().GetTimeScale(), Time::kNormalTimeScale);
    }

}  // namespace BECore::Tests
