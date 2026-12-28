// What an open edit group refuses of `editor_command`: the rule is the command row's (`EditorCommand::sceneGroup`), because a row of the editor saves,
// takes back or writes the scene as a control method does.

#include <BECore/Control/ControlClient.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlGroup.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/SceneTestSupport.h>
#include <Widgets/EditorLayout/EditorCommandControl.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kScenes = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Thing"><components><component type="TransformComponent" x="1" y="2"/></components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        class EmittedCommands : public SubscriptionHolder {
        public:
            EmittedCommands() {
                Subscribe<EditorCommandEvent, &EmittedCommands::OnCommand>(this);
            }

            size_t count = 0;

        private:
            void OnCommand(const EditorCommandEvent& /*event*/) {
                ++count;
            }
        };

        class EditGroupCommandRulesTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(kScenes));
                _manager = LoadTestScenes(deserializer);
                _manager->Initialize();
                EngineEnvironment::UseSceneManager(_manager);
                CoreManager::GetSceneEditHistory().Clear();
                ASSERT_NE(_manager->GetActiveScene(), nullptr);
                const auto provider = [this] { return _manager->GetActiveScene(); };
                RegisterSceneControl(_service, provider, {}, &CoreManager::GetSceneEditHistory());
                RegisterSceneGroupControl(_service, provider, CoreManager::GetSceneEditHistory());
                RegisterEditorCommandControl(_service, [] { return GetEditorCommands(); }, [] { return Vector<String>(); });
                _alpha = _service.OpenLocalClient("alpha");
                _beta = _service.OpenLocalClient("beta");
            }

            void TearDown() override {
                UnregisterEditorCommandControl(_service);
                CoreManager::GetSceneEditHistory().Clear();
                EngineEnvironment::UseSceneManager({});
                _manager.Reset();
            }

            ControlReply CallAs(const IntrusivePtr<ControlClient>& client, StringView method, StringView params) {
                ControlReply reply;
                _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, client);
                _service.Drain();
                _service.EndFrame();  // `editor_command` answers after the frame its command ran in
                return reply;
            }

            void OpenGroupOfAlpha() {
                const ControlReply begun = CallAs(_alpha, "edit_begin", R"({"label":"Half done"})");
                ASSERT_TRUE(begun.IsOk()) << begun.ErrorMessage().c_str();
                const ControlReply set = CallAs(_alpha, "scene_set", R"({"node":"Thing","component":"TransformComponent","path":"x","value":7})");
                ASSERT_TRUE(set.IsOk()) << set.ErrorMessage().c_str();
            }

            void ExpectRefused(const IntrusivePtr<ControlClient>& client, StringView params) {
                const size_t before = _emitted.count;
                const ControlReply reply = CallAs(client, "editor_command", params);
                EXPECT_EQ(StringView(reply.ErrorCode()), "edit_open") << String(params).c_str();
                EXPECT_EQ(_emitted.count, before) << String(params).c_str();
            }

            void ExpectRun(const IntrusivePtr<ControlClient>& client, StringView params) {
                const size_t before = _emitted.count;
                const ControlReply reply = CallAs(client, "editor_command", params);
                EXPECT_TRUE(reply.IsOk()) << String(params).c_str() << ": " << reply.ErrorMessage().c_str();
                EXPECT_EQ(_emitted.count, before + 1) << String(params).c_str();
            }

            ControlService _service;
            IntrusivePtr<SceneManager> _manager;
            IntrusivePtr<ControlClient> _alpha;
            IntrusivePtr<ControlClient> _beta;
            EmittedCommands _emitted;
        };

        constexpr StringView kRefusedToAll[] = {
            "scene.save",
            "file.saveAll",
            "sceneEditor.saveOverDisk",
            "sceneEditor.reloadFromDisk",
            "scene.openSave",
            "scene.openDiscard",
            "edit.undo",
            "edit.redo",
            "history.jump",
            "history.restoreConfirm",
            "history.restoreFile",
            "sceneEditor.newNodeFile",
            "sceneDialogs.newNodeFile",
            "config.save",
            "configEditor.saveOverDisk",
            "configEditor.reload",
            "configEditor.reloadDiscard",
            "assetBrowser.confirm",
            "fileChanges.apply",
            "fileChanges.applyAll",
            "stringTable.save",
        };

        constexpr StringView kRefusedToOthers[] = {
            "sceneEditor.addNodeFile",
            "sceneEditor.renameNode",
            "sceneDialogs.addNode",
            "sceneDialogs.addComponent",
            "particles.applyPreset",
            "artgen.accept",
            "artInbox.accept",
            "scene.open",
            "scene.new",
            "scene.deleteConfirm",
        };

        /// The quiet rows of the prefixes where a row may be refused
        constexpr StringView kQuietRows[] = {
            "file.quit",
            "file.restart",
            "sceneEditor.addComponent",
            "sceneEditor.selectNode",
            "sceneEditor.selectionBack",
            "sceneEditor.selectionForward",
            "sceneDialogs.cancel",
            "scene.listOpened",
            "scene.openCancel",
            "scene.delete",
            "scene.deleteCancel",
            "history.restore",
            "history.restoreCancel",
            "particles.pause",
            "particles.restart",
            "particles.burst",
            "particles.savePreset",
            "artgen.service",
            "artgen.setup",
            "artgen.preset",
            "artgen.saveAsOpened",
            "artgen.reference",
            "artgen.run",
            "artgen.listen",
            "artgen.pasteToken",
            "artgen.signOut",
            "artInbox.refresh",
            "artInbox.select",
            "artInbox.get",
            "artInbox.choose",
            "artInbox.reject",
            "artInbox.unmark",
            "artInbox.rejectOrder",
            "artInbox.listen",
            "configEditor.select",
            "configEditor.reloadCancel",
            "configEditor.saveRefusedCancel",
            "assetBrowser.rescan",
            "assetBrowser.delete",
            "assetBrowser.rename",
            "assetBrowser.make",
            "assetBrowser.cancel",
            "assetBrowser.reveal",
            "assetBrowser.filter",
            "assetBrowser.collapseAll",
            "assetBrowser.toggleGrid",
            "assetBrowser.closeFile",
            "fileChanges.rescan",
            "stringTable.select",
            "stringTable.revert",
            "stringTable.addKey",
            "stringTable.renameKey",
            "stringTable.deleteKey",
            "stringTable.deleteConfirm",
            "stringTable.deleteCancel",
            "stringTable.makePlural",
        };

        /// The prefixes whose rows write no node file, screen or scene file and take none in from disk (a save of another config is quiet): a new one is
        /// named here or its rows one by one. `terminal.revertTab` does take scene steps back: `editor_command` is denied it, and the revert itself refuses
        /// under a group
        constexpr StringView kQuietPrefixes[] = {
            "activity.",   "appPanel.", "artSources.",    "console.",  "document.", "editLayer.",   "export.",      "fieldHelp.", "help.",     "layouts.",
            "mcpConnect.", "mode.",     "phone.",         "physics.",  "play.",     "poolStrings.", "preferences.", "profiler.",  "project.",  "remote.",
            "scenario.",   "shaders.",  "spriteLibrary.", "terminal.", "texture.",  "themeEditor.", "todo.",        "view.",      "viewport.", "workspace.",
        };

        template <size_t N>
        bool Lists(const StringView (&ids)[N], StringView id) {
            return eastl::find(ids, ids + N, id) != ids + N;
        }

        bool IsUnderQuietPrefix(StringView id) {
            return eastl::any_of(eastl::begin(kQuietPrefixes), eastl::end(kQuietPrefixes), [id](StringView prefix) { return id.starts_with(prefix); });
        }

        constexpr StringView kSave = R"({"id":"scene.save"})";
        constexpr StringView kSaveAll = R"({"id":"file.saveAll"})";
        constexpr StringView kAddNodeFile = R"({"id":"sceneEditor.addNodeFile","argument":"nodes/Hud"})";
        constexpr StringView kSaveConfig = R"({"id":"config.save"})";
        constexpr StringView kQuietRow = R"({"id":"view.console"})";

    }  // namespace

    TEST_F(EditGroupCommandRulesTest, ASaveIsRefusedToAllAndASceneWriteToAllButTheOwnerWhileAGroupIsOpen) {
        OpenGroupOfAlpha();

        ExpectRefused(_beta, kSave);
        ExpectRefused(_beta, kSaveAll);
        ExpectRefused(_beta, kAddNodeFile);
        ExpectRefused(_alpha, kSave);
        ExpectRefused(_beta, kSaveConfig);
        ExpectRefused(_alpha, kSaveConfig);
        ExpectRun(_alpha, kAddNodeFile);
        ExpectRun(_beta, kQuietRow);

        const ControlReply committed = CallAs(_alpha, "edit_commit", {});
        ASSERT_TRUE(committed.IsOk()) << committed.ErrorMessage().c_str();
        ExpectRun(_beta, kSave);
        ExpectRun(_beta, kSaveAll);
        ExpectRun(_beta, kAddNodeFile);
        ExpectRun(_alpha, kSave);
        ExpectRun(_beta, kSaveConfig);
    }

    TEST(EditGroupCommandRulesTableTest, EveryRowThatSavesOrWritesTheSceneSaysSoInTheTable) {
        for (const EditorCommand& row : GetEditorCommands()) {
            const StringView id = row.id.ToStringView();
            const String name(id.data(), id.size());
            if (Lists(kRefusedToAll, id)) {
                EXPECT_EQ(row.sceneGroup, SceneGroupRule::Never) << name.c_str();
            } else if (Lists(kRefusedToOthers, id)) {
                EXPECT_EQ(row.sceneGroup, SceneGroupRule::Others) << name.c_str();
            } else {
                EXPECT_EQ(row.sceneGroup, SceneGroupRule::Nothing) << name.c_str();
                EXPECT_TRUE(Lists(kQuietRows, id) || IsUnderQuietPrefix(id)) << name.c_str() << ": say in this test what an open edit group refuses of the row";
            }
        }
        for (const StringView id : kRefusedToAll) {
            EXPECT_NE(FindEditorCommand(id), nullptr) << String(id.data(), id.size()).c_str();
        }
        for (const StringView id : kRefusedToOthers) {
            EXPECT_NE(FindEditorCommand(id), nullptr) << String(id.data(), id.size()).c_str();
        }
        for (const StringView id : kQuietRows) {
            EXPECT_NE(FindEditorCommand(id), nullptr) << String(id.data(), id.size()).c_str();
        }
    }

}  // namespace BECore::Tests
