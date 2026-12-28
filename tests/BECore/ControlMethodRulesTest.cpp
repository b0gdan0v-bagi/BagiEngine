// What an open edit group and a recording do with every control method: one table, checked against a walk of the registered methods and against the
// behaviour of the group gate and the recorder. A new method fails here until it has a row.

#include <Apps/AppControl.h>
#include <Apps/StateDumpControl.h>
#include <BECore/Audio/AudioControl.h>
#include <BECore/Audio/AudioManager.h>
#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlJobsControl.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/PlayControl.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputControl.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/InputMapControl.h>
#include <BECore/Input/InputSequenceControl.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Profiler/ProfilerControl.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/Render3D/RenderQuality.h>
#include <BECore/Renderer/Render3D/RenderQualityControl.h>
#include <BECore/Scenario/EngineScenarioHost.h>
#include <BECore/Scenario/ScenarioControl.h>
#include <BECore/Scenario/ScenarioFile.h>
#include <BECore/Scenario/ScenarioHost.h>
#include <BECore/Scenario/ScenarioRecorder.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlComponents.h>
#include <BECore/Scene/SceneControlFind.h>
#include <BECore/Scene/SceneControlGroup.h>
#include <BECore/Scene/SceneControlImport.h>
#include <BECore/Scene/SceneControlLists.h>
#include <BECore/Scene/SceneControlPut.h>
#include <BECore/Scene/SceneControlSnapshot.h>
#include <BECore/Scene/SceneControlStructure.h>
#include <BECore/Scene/SceneControlUndo.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeControl.h>
#include <BECore/Scene/ScenePickControl.h>
#include <BECore/Scene/SceneSaveControl.h>
#include <BECore/Scene/Spatial/FrameCostControl.h>
#include <BECore/Scene/Spatial/SceneClickControl.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UIControl.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/ContentValidateControl.h>
#include <BECore/Widgets/DocumentControl.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <BECore/Widgets/EditorStateControl.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/SceneTestSupport.h>
#include <CoreSDL/SDLScreenshot.h>
#include <LuauHost/ScriptControl.h>
#include <Physics/PhysicsDebugControl.h>
#include <Physics/PhysicsSimulationControl.h>
#include <Physics/PhysicsWalkControl.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/AssetInspector/AssetFilesControl.h>
#include <Widgets/AssetInspector/AssetInspectorControl.h>
#include <Widgets/AssetInspector/AssetInspectorWidget.h>
#include <Widgets/AssetInspector/TerrainFilesControl.h>
#include <Widgets/EditorLayout/EditorCommandControl.h>
#include <Widgets/Export/Device/ExportDevice.h>
#include <Widgets/Export/Device/ExportDeviceControl.h>
#include <Widgets/Feedback/AgentChanges.h>
#include <Widgets/Feedback/AgentChangesControl.h>
#include <Widgets/Feedback/ProjectHistoryControl.h>
#include <Widgets/Feedback/ProjectHistorySession.h>
#include <Widgets/PanelAssets/PanelRootControl.h>
#include <Widgets/SceneEditor/EditorSelectionControl.h>
#include <Widgets/Todo/TodoContextControl.h>
#include <Widgets/Todo/TodoContextSource.h>
#include <Widgets/Viewport/ViewportCapture.h>
#include <Widgets/Viewport/ViewportControl.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// What a client that does not own the open group gets. DependsOnDocument: `scene` names what a call on a scene document gets
        CORE_ENUM(GroupRule, uint8_t, Read, OwnerOnly, Never, DependsOnDocument)

        struct Row {
            StringView method;
            GroupRule group = GroupRule::Read;
            StringView notWritten;                // why a recording has no line for it; empty: the recording writes it
            StringView ungated;                   // what a `Read` row changes while another client's group is open; empty: nothing
            GroupRule onScene = GroupRule::Read;  // of a DependsOnDocument row
        };

        // Why a recording has no line
        constexpr StringView kReads = "changes nothing";
        constexpr StringView kService = "a matter of the connection or the recorder's own";
        constexpr StringView kTime = "the recording writes the game time that passed as `step` lines of its own";
        constexpr StringView kContent = "an edit of the project, which no scenario line may make";
        constexpr StringView kEditor = "the editor's own panels and state, which no scenario line may drive";
        constexpr StringView kRefused = "refused while a recording runs, so no line could say it";
        /// A scenario line may make this call, but the recording does not keep it: the replay differs from the play
        constexpr StringView kDropped = "DROPPED: changes the app and a scenario may call it, but the recording writes no line";

        constexpr StringView kUnsayable = "DROPPED: changes the app and no scenario line may, so the replay differs from the play";

        // What a `Read` row changes past an open group
        constexpr StringView kApp = "the running app, which a scene write of the group does not address";
        constexpr StringView kSceneByName = "can write a scene object reached through a root or a script, past the gate";
        constexpr StringView kFiles = "files of the project";
        constexpr StringView kEditorState = "the state of the editor";

        constexpr Row Read(StringView method, StringView notWritten, StringView ungated = {}) {
            return {method, GroupRule::Read, notWritten, ungated};
        }
        constexpr Row Input(StringView method) {
            return {method, GroupRule::Read, {}, kApp};
        }
        constexpr Row Edit(StringView method) {
            return {method, GroupRule::OwnerOnly, kContent};
        }
        constexpr Row ByDocument(StringView method, GroupRule onScene, StringView notWritten = kContent) {
            return {method, GroupRule::DependsOnDocument, notWritten, {}, onScene};
        }

        constexpr Row kRows[] = {
            // The service
            Read("client_hello", kService),
            Read("ping", kReads),
            Read("status", kReads),
            Read("step", kTime, kApp),
            Read("pause", kTime, kApp),
            Read("resume", kTime, kApp),
            Read("list_methods", kReads),
            Read("log_mark", kReads),
            Read("log_since", kReads),
            Read("log_subscribe", kService),
            Read("batch", "the calls inside it are recorded or refused by their own rules"),
            Read("quit", kService),
            Read("job_status", kReads),
            Read("job_cancel", kEditor, kEditorState),
            Read("job_list", kReads),
            Read("subscribe_event", kService),
            Read("unsubscribe_event", kService),
            Read("emit_event", kUnsayable, kApp),
            Read("get_property", kReads),
            Read("set_property", kUnsayable, kSceneByName),
            Read("call_method", kUnsayable, kSceneByName),
            Read("list_types", kReads),
            Read("describe_type", kReads),
            Read("schema", kReads),
            Read("explain_value", kReads),
            Read("set_window", kDropped, kEditorState),
            Read("bindings_state", kReads),
            Read("board_state", kReads),
            Read("asset_stats", kReads),
            Read("pool_strings", kReads),
            Read("files_rescan", kContent, kFiles),
            Read("files_apply", kContent, kFiles),
            Read("frame_stats", kReads),
            Read("memory_stats", kReads),
            Read("profiler_dump", kService),
            Read("zone_allocs", kReads),
            Read("frame_costs", kReads),
            Read("audio_state", kReads),
            Read("audio_set", kUnsayable, kApp),
            Read("render_quality_state", kReads),
            Read("render_quality_set", kEditor, kEditorState),
            Read("render_quality_preview", kEditor, kEditorState),
            Read("tutorial_state", kReads),
            Read("tutorial_start", kUnsayable, kApp),
            Read("tutorial_advance", kUnsayable, kApp),
            Read("tutorial_skip", kUnsayable, kApp),
            Read("screenshot", kReads),
            Read("clipboard_set", kEditor, kEditorState),
            Read("clipboard_get", kReads),
            Read("clipboard_paste", kUnsayable, kApp),

            // The app, the run and its state
            Read("play", "the recording starts its own Play", kApp),
            Read("stop", "ends the recording", kApp),
            Read("set_time_scale", kTime, kApp),
            Read("list_apps", kReads),
            Read("switch_app", kUnsayable, kApp),
            Read("reset", kDropped, kApp),
            Read("get_state", kReads),
            Read("list_actions", kReads),
            Read("perform_action", kDropped, kApp),
            Read("set_state", kDropped, kApp),
            Read("run_until", kTime, kApp),
            Read("record_start", kEditor, kEditorState),
            Read("record_stop", kEditor, kFiles),
            Read("replay", kEditor, kApp),
            Read("state_dump", kReads),
            Read("state_load", kRefused, kApp),
            Read("scenario_list", kReads),
            Read("scenario_write", kContent, kFiles),
            Read("scenario_run", kEditor, kApp),

            // Input
            Input("click_at"),
            Input("drag_at"),
            Input("wheel_at"),
            Input("key_down"),
            Input("key_up"),
            Input("mouse_move"),
            Input("input_action"),
            Input("input_play"),
            Input("ui_click"),
            Input("ui_type"),
            Input("ui_back"),
            Input("scene_click"),
            Input("walk_to"),
            Read("input_state", kReads),
            Read("ui_tree", kReads),
            Read("imgui_find", kReads),
            Read("imgui_input", kEditor, kSceneByName),

            // The scene
            Read("scene_tree", kReads),
            Read("scene_get", kReads),
            Read("scene_find", kReads),
            Read("scene_pick", kReads),
            Read("scene_snapshot", kReads),
            Read("history", kReads),
            Edit("scene_set"),
            Edit("scene_set_node"),
            Edit("scene_add_node"),
            Edit("scene_remove_node"),
            Edit("scene_move_node"),
            Edit("scene_rename_node"),
            Edit("scene_duplicate_node"),
            Edit("scene_add_component"),
            Edit("scene_remove_component"),
            Edit("scene_move_component"),
            Edit("scene_list_insert"),
            Edit("scene_list_remove"),
            Edit("scene_put"),
            Edit("scene_import_layout"),
            {"scene_save", GroupRule::Never, kContent},
            // The group's own methods: their refusals come from the handlers, not from the gate
            Read("edit_begin", kContent),
            Read("edit_commit", kContent),
            Read("edit_rollback", kContent),
            ByDocument("undo", GroupRule::Never),
            ByDocument("redo", GroupRule::Never),

            // Documents, scripts and the project
            Read("doc_list", kReads),
            Read("doc_get", kReads),
            Read("doc_open", kEditor, kEditorState),
            Read("doc_snapshot", kReads),
            ByDocument("doc_set", GroupRule::OwnerOnly),
            ByDocument("doc_put", GroupRule::OwnerOnly),
            ByDocument("doc_list_insert", GroupRule::OwnerOnly),
            ByDocument("doc_list_remove", GroupRule::OwnerOnly),
            ByDocument("doc_save", GroupRule::Never),
            Read("content_validate", kReads),
            Read("editor_state", kReads),
            Read("script_list", kReads),
            Read("script_read", kReads),
            Read("script_write", kContent, kFiles),
            Read("script_reload", kContent, kSceneByName),
            Read("script_guide", kReads),
            Read("script_profile", kService),
            Read("script_log", kReads),
            Read("script_state", kReads),
            Read("physics_debug_draw", kEditor, kEditorState),
            Read("physics_pause", kUnsayable, kApp),
            Read("physics_step", kTime, kApp),

            // The editor
            Read("viewport_screenshot", kReads),
            Read("device_screenshot", kEditor, kFiles),
            Read("editor_selection", kReads),
            Read("editor_context", kReads),
            Read("editor_commands", kReads),
            // Ungated by the group: entry edit-group-gate-win
            Read("editor_command", kEditor, "edit-group-gate-win: a command of the editor, an undo or a save among them, runs under another's group"),
            Read("editor_panels", kReads),
            Read("editor_panel_set", kEditor, kEditorState),
            Read("editor_changes", kReads),
            Read("editor_change_settle", kEditor, kFiles),
            Read("project_history", kReads),
            Read("project_restore", kContent, kFiles),
            Read("asset_open", kEditor, kEditorState),
            Read("asset_inspectors", kReads),
            Read("asset_list", kReads),
            Read("asset_import", kContent, kFiles),
            Read("asset_make", kContent, kFiles),
            Read("asset_delete", kContent, kFiles),
            Read("model_check", kReads),
            Read("model_make_lods", kContent, kFiles),
            Read("terrain_edit", kContent, kFiles),
            Read("terrain_paint", kContent, kFiles),

            // Art generation
            Read("artgen_poll", kService, kEditorState),
            Read("artgen_progress", kService, kEditorState),
            Read("artgen_image", kService, kFiles),
            Read("artgen_done", kService, kEditorState),
            Read("artgen_spend_report", kService, kEditorState),
            Read("artgen_setup_report", kService, kEditorState),
            Read("artgen_setup", kEditor, kEditorState),
            Read("artgen_generate", kEditor, kEditorState),
            Read("artgen_cancel", kEditor, kEditorState),
            Read("artgen_state", kReads),
            Edit("artgen_accept"),
            Read("artgen_enqueue", kEditor, kFiles),
            Read("artgen_set", kReads),
            Read("artgen_pick", kEditor, kFiles),
            Read("artgen_retry", kEditor, kFiles),
            Read("artgen_accept_set", kContent, kFiles),
            Read("artgen_keep", kEditor, kFiles),
            Read("artgen_more", kEditor, kFiles),
            Read("artgen_inbox", kEditor, kFiles),
            Read("artgen_sources", kEditor, kEditorState),
            Read("artgen_save_preset", kContent, kFiles),
        };

        const Row* FindRow(StringView method) {
            for (const Row& row : kRows) {
                if (row.method == method) {
                    return &row;
                }
            }
            return nullptr;
        }

        /// Every method this binary can register without a window: a service of its own with each registration, and the engine's service, which catches
        /// a registration that CoreManager gained. Handlers are never called, so what they would reach is not made
        Vector<String> RegisteredMethods() {
            SceneEditHistory history;
            ContentDocuments documents;
            EditorDocuments panels;
            ViewportCaptureSlot viewport;
            AudioManager audio;
            AgentChanges changes;
            ProjectHistorySession projectHistory;
            TodoContextSource todoContext;
            ArtGenSession artGen;
            ExportDevice device;
            ControlService service;
            ExportDeviceControl deviceControl;
            const auto scene = []() -> Scene* { return nullptr; };
            const auto editor = [] { return true; };
            const auto no = [] { return false; };
            RegisterControlBuiltins(service);
            RegisterAppControl(service);
            RegisterStateDumpControl(service);
            RegisterSceneControl(service, scene, {}, &history);
            RegisterSceneFindControl(service, scene);
            RegisterSceneNodeControl(service, scene, &history);
            RegisterSceneSnapshotControl(service, scene);
            RegisterSceneStructureControl(service, scene, no, history);
            RegisterSceneComponentsControl(service, scene, history);
            RegisterSceneListsControl(service, scene, history, no);
            RegisterScenePutControl(service, scene, no, history);
            RegisterSceneImportControl(service, scene, no, history, CoreManager::GetFileSystem());
            RegisterSceneSaveControl(service, scene, []() -> ConfigManager* { return nullptr; });
            RegisterScenePickControl(service, scene, no);
            RegisterSceneClickControl(service, scene);
            RegisterSceneGroupControl(service, scene, history);
            RegisterSceneUndoControl(service, scene, history, {&documents, &panels, editor});
            RegisterFrameCostControl(service, scene, CoreManager::GetRenderQuality(), CoreManager::GetFrameStats());
            RegisterRenderQualityControl(service, CoreManager::GetRenderQuality());
            RegisterAudioControl(service, audio);
            RegisterDocumentControl(service, documents, panels, editor);
            RegisterContentValidateControl(service, {scene, []() -> ConfigManager* { return nullptr; }, []() -> const TextureLibrary* { return nullptr; }, &documents, &panels, editor});
            RegisterEditorStateControl(service, panels);
            RegisterEditorSelectionControl(service);
            RegisterViewportControl(service, viewport);
            RegisterScriptControl(service);
            RegisterProfilerControl(service);
            RegisterPlayControl(service, CoreManager::GetPlaySession(), CoreManager::GetTime(), [] { return RunMode::Editor; });
            RegisterUIControl(service);
            RegisterInputControl(service);
            RegisterInputMapControl(service, CoreManager::GetInputMap());
            RegisterInputSequenceControl(service, CoreManager::GetInputMap());
            RegisterScreenshotControl(service);
            deviceControl.Register(service, device);
            RegisterEditorCommandControl(service, [] { return GetEditorCommands(); }, [] { return Vector<String>(); });
            RegisterPanelRootControl(service);
            RegisterAgentChangesControl(service, changes);
            RegisterProjectHistoryControl(service, projectHistory);
            RegisterTodoContextControl(service, todoContext);
            RegisterJobsControl(service);
            RegisterPhysicsDebugControl(service);
            RegisterPhysicsSimulationControl(service);
            RegisterPhysicsWalkControl(service);
            const auto assets = New<AssetInspectorWidget>();
            RegisterAssetFilesControl(service, *assets);
            RegisterAssetInspectorControl(service, *assets);
            RegisterTerrainFilesControl(service, *assets);
            artGen.RegisterControl(service);
            EngineScenarioHost scenarioHost([] { return RunMode::Editor; });
            const ScenarioControl scenarios(service, scenarioHost, CoreManager::GetFileSystem());

            Vector<String> names;
            const auto add = [&names](const ControlService& from) {
                for (const ControlMethodListing& method : from.GetMethods()) {
                    // A test of the shard may have left a method of its own on the engine's service
                    if (!StringView(method.name).starts_with("test_") && eastl::find(names.begin(), names.end(), method.name) == names.end()) {
                        names.push_back(method.name);
                    }
                }
            };
            add(service);
            add(CoreManager::GetControlService());

            UnregisterTerrainFilesControl(service);
            UnregisterAssetInspectorControl(service);
            UnregisterAssetFilesControl(service);
            UnregisterAgentChangesControl(service);
            UnregisterProjectHistoryControl(service);
            UnregisterTodoContextControl(service);
            UnregisterPanelRootControl(service);
            UnregisterEditorCommandControl(service);
            UnregisterViewportControl(service);
            UnregisterEditorSelectionControl(service);
            return names;
        }

        void RegisterStub(ControlService& service, StringView method) {
            service.RegisterHandler(method, [](ControlCall& call) { call.ReplyEmpty(); });
        }

        constexpr const char* kGateScenes = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes><node name="Thing"/></nodes></scene>
</scenes></SceneManager>)";

        class ControlMethodRulesTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }
        };

        /// Host of a recording whose app has run one frame: the frames after it take no game time, so the recording writes no `step` of its own
        class StillHost final : public IScenarioHost {
        public:
            bool IsEditorRunMode() const override {
                return true;
            }
            bool IsPlayRunning() const override {
                return playing;
            }
            void ClearTestValues() override {}
            String GetOpenScene() const override {
                return "Main";
            }
            bool OpenScene(StringView) override {
                return true;
            }
            double GetFrameSeconds() const override {
                return frameSeconds;
            }
            Optional<double> GetLastGameFrameMs() const override {
                return std::nullopt;
            }
            String GetPictureFolder() const override {
                return {};
            }

            bool playing = false;
            double frameSeconds = 0.0;
        };

    }  // namespace

    TEST_F(ControlMethodRulesTest, EveryMethodHasOneRowAndEveryRowAMethod) {
        const Vector<String> methods = RegisteredMethods();
        for (const String& method : methods) {
            EXPECT_NE(FindRow(method), nullptr) << "no row for the method " << method.c_str() << ": say what an open edit group and a recording do with it";
        }
        for (const Row& row : kRows) {
            EXPECT_TRUE(eastl::find(methods.begin(), methods.end(), String(row.method)) != methods.end()) << "a row for no method: " << row.method.data();
            EXPECT_EQ(FindRow(row.method), &row) << "two rows: " << row.method.data();
        }
    }

    TEST_F(ControlMethodRulesTest, AnOpenGroupOfAnotherClientRefusesWhatTheRowSays) {
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(kGateScenes));
        const IntrusivePtr<SceneManager> manager = LoadTestScenes(deserializer);
        manager->Initialize();
        Scene* const scene = manager->GetSceneByName("Main"_intern);
        SceneEditHistory history;
        ControlService service;
        RegisterSceneGroupControl(service, [scene] { return scene; }, history);
        const IntrusivePtr<ControlClient> owner = service.OpenLocalClient("owner");
        const IntrusivePtr<ControlClient> other = service.OpenLocalClient("other");

        const auto call = [&service](const IntrusivePtr<ControlClient>& client, StringView method, StringView params) {
            ControlReply reply;
            service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, client);
            service.Drain();
            return reply;
        };
        ASSERT_TRUE(call(owner, "edit_begin", R"({"label":"rules"})").IsOk());
        // The gate stays; every handler becomes one that only answers, so a refusal can only be the gate's
        for (const Row& row : kRows) {
            RegisterStub(service, row.method);
        }

        const auto expect = [&](StringView method, GroupRule rule, StringView params) {
            const ControlReply ofOther = call(other, method, params);
            const ControlReply ofOwner = call(owner, method, params);
            EXPECT_EQ(StringView(ofOther.ErrorCode()), StringView(rule == GroupRule::Read ? "" : "edit_open")) << method.data() << " by another client " << params.data();
            EXPECT_EQ(StringView(ofOwner.ErrorCode()), StringView(rule == GroupRule::Never ? "edit_open" : "")) << method.data() << " by the owner " << params.data();
        };
        for (const Row& row : kRows) {
            // Ungated in the product: entry edit-group-gate-win
            if (row.method == "editor_command") {
                continue;
            }
            if (row.group != GroupRule::DependsOnDocument) {
                expect(row.method, row.group, "{}");
                continue;
            }
            expect(row.method, row.onScene, R"({"document":"scene:Main"})");
            expect(row.method, GroupRule::Read, R"({"document":"material:stone"})");
        }
        ASSERT_NE(history.GetOpenGroup(), nullptr) << "the group has to have been open all along";
        history.Clear();
    }

    TEST_F(ControlMethodRulesTest, ARecordingHasALineExactlyForTheRowsThatSayWritten) {
        ControlService service;
        StillHost host;
        String written;
        ScenarioRecorder recorder(service, host, [&written](StringView, StringView text) -> std::expected<void, ControlError> {
            written.assign(text.begin(), text.end());
            return {};
        });
        recorder.SetInputDoors(CoreManager::GetUIInput(), CoreManager::GetInputMap());
        for (const Row& row : kRows) {
            RegisterStub(service, row.method);
        }
        service.RegisterHandler("play", [&host](ControlCall& call) {
            host.playing = true;
            call.ReplyEmpty();
        });
        service.RegisterHandler("stop", [&host](ControlCall& call) {
            host.playing = false;
            call.ReplyEmpty();
        });
        service.RegisterHandler("list_apps", [](ControlCall& call) {
            call.Reply([](JsonWriter& writer) {
                writer.BeginObject();
                writer.Member("active", "Fake");
                writer.EndObject();
            });
        });
        const IntrusivePtr<ControlClient> agent = service.OpenLocalClient("agent");
        const auto cycle = [&service] {
            service.Drain();
            service.EndFrame();
        };

        for (const Row& row : kRows) {
            SCOPED_TRACE(row.method.data());
            written.clear();
            host.playing = false;
            host.frameSeconds = 1.0 / 60.0;
            ASSERT_TRUE(recorder.Start("walk").has_value());
            cycle();
            // The frame after the one that started the app would take game time and become a `step` line
            host.frameSeconds = 0.0;
            cycle();
            service.Post(MakeRequestText(1, row.method, "{}"), [](const String&) {}, agent);
            cycle();
            if (recorder.IsRecording()) {
                ASSERT_TRUE(recorder.Stop().has_value());
            }
            cycle();

            const std::expected<Scenario, ScenarioFileError> scenario = ParseScenario(written);
            ASSERT_TRUE(scenario.has_value()) << "no recording was written";
            ASSERT_FALSE(scenario->steps.empty());
            size_t lines = 0;
            // The last line is the recorder's own `status`
            for (size_t i = 0; i + 1 < scenario->steps.size(); ++i) {
                lines += StringView(scenario->steps[i].method) == row.method ? 1 : 0;
            }
            EXPECT_EQ(lines, row.notWritten.empty() ? 1u : 0u);
        }
        CoreManager::GetInputMap().ReleaseAll();
    }

}  // namespace BECore::Tests
