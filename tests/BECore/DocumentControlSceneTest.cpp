// The active scene as a document of the `doc_*` methods, over a scene, a history and a ConfigManager of the test's own on a temporary folder.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/ControlTouches.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Scene/Components/ChangeToRandomColorDebugComponent.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneDocumentSource.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/DocumentControl.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SceneEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kSceneConfig = R"(<?xml version="1.0" encoding="UTF-8"?>
<SceneManager>
  <scenes>
    <scene type="Scene" name="Main">
      <nodes>
        <!-- the box the tests edit -->
        <node name="Box">
          <components>
            <component type="TransformComponent" x="10" y="20" />
            <component type="RectComponent" width="30" height="40" />
            <component type="QuadRendererComponent">
              <color r="1" g="2" b="3" a="4" />
            </component>
            <component type="ChangeToRandomColorDebugComponent" />
          </components>
          <children>
            <node name="Lid" />
          </children>
        </node>
      </nodes>
    </scene>
  </scenes>
</SceneManager>
)";

        constexpr const char* kThreeScenes = R"(<?xml version="1.0" encoding="UTF-8"?>
<SceneManager>
  <scenes>
    <scene type="Scene" name="Main"><nodes><node name="Box" /></nodes></scene>
    <scene type="Scene" name="Menu"><nodes /></scene>
    <scene type="Scene" name="Credits"><nodes /></scene>
  </scenes>
</SceneManager>
)";

        constexpr StringView kX = R"({"document":"scene:Main","node":"Box","component":"TransformComponent","path":"x"})";
        constexpr StringView kSetX = R"({"document":"scene:Main","node":"Box","component":"TransformComponent","path":"x","value":77})";
        constexpr StringView kSetLayer = R"({"document":"scene:Main","node":"Box","path":"layer","value":3})";
        constexpr StringView kSetEnabled = R"({"document":"scene:Main","node":"Box","component":"QuadRendererComponent","path":"enabled","value":false})";
        constexpr StringView kSave = R"({"document":"scene:Main"})";
        constexpr StringView kOpen = R"({"path":"config/SceneConfig.xml"})";

    }  // namespace

    /// The scene source with a service, a registry, a history and a config folder of its own: nothing shipped is written
    class DocumentControlSceneTest : public ::testing::Test, public SubscriptionHolder {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _folder = TestTempDirectory("BagiEngineDocumentControlSceneTest");
            RemoveDirectory(_folder);
            WriteFile(ConfigFile(), kSceneConfig);
            RegisterDocumentControl(_service, _documents, _panels, [] { return true; });
            _client = _service.OpenLocalClient("tool");
            _source = MakeUnique<SceneDocumentSource>([this] { return _active; }, [this] { return _authoring; }, _history, [this] { return _provided; }, _service,
                                                      [this] { return _manager ? _manager->GetScenes() : Span<const IntrusivePtr<Scene>>(); });
            _handle = _documents.Add(*_source);
            Subscribe<SceneEvents::SceneNodeEditedEvent, &DocumentControlSceneTest::OnEdited>(this);
            Subscribe<SceneEvents::SceneSavedEvent, &DocumentControlSceneTest::OnSaved>(this);
        }

        void TearDown() override {
            _history.Clear();
            _manager.Reset();
            RemoveDirectory(_folder);
        }

        Path ConfigFile() const {
            return _folder / "root" / "config" / "SceneConfig.xml";
        }

        /// The scenes of the temporary SceneConfig, Main active, with the content overlay when @p overlay. Use through ASSERT_NO_FATAL_FAILURE
        void Start(bool overlay = false) {
            _fileSystem.AddContentRoot(_folder / "root");
            if (overlay) {
                ASSERT_TRUE(_fileSystem.SetContentOverlay(_folder / "overlay"));
            }
            _fileSystem.Initialize();
            _configs.Initialize();
            _manager = LoadSceneManager(_configs.GetConfig(ConfigNames::scene), MakeFileSystemNodeLoader(_fileSystem));
            _manager->Initialize();
            _active = _manager->GetSceneByName("Main"_intern);
            ASSERT_NE(_active, nullptr);
            _provided = &_configs;
        }

        /// As a client, whose writes the touch record keeps
        ControlReply Call(StringView method, StringView params = {}) {
            ControlReply reply;
            _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, _client);
            _service.Drain();
            return reply;
        }

        /// The raw `value` of the answer, or the code of the refusal
        String Value(StringView method, StringView params) {
            const ControlReply reply = Call(method, params);
            return reply.IsOk() ? RawOf(reply.Result(), "value") : String(reply.ErrorCode());
        }

        SceneNode& Box() {
            return Require(FindNodeBelow(_active->GetRootNode(), "Box"));
        }

        TransformComponent& Transform() {
            return Require(Box().GetComponent<TransformComponent>());
        }

        ControlService _service;
        IntrusivePtr<ControlClient> _client;
        SceneEditHistory _history;
        Path _folder;
        FileSystem _fileSystem;
        ConfigManager _configs{_fileSystem};
        IntrusivePtr<SceneManager> _manager;
        Scene* _active = nullptr;            // what the providers give
        ConfigManager* _provided = nullptr;  // the same
        bool _authoring = true;
        ContentDocuments _documents;
        EditorDocuments _panels;
        UniquePtr<SceneDocumentSource> _source;
        ContentDocumentsHandle _handle;
        int _edited = 0;
        Vector<const Scene*> _saved;

    private:
        void OnEdited(const SceneEvents::SceneNodeEditedEvent& /*event*/) {
            ++_edited;
        }

        void OnSaved(const SceneEvents::SceneSavedEvent& event) {
            _saved.push_back(event.scene);
        }
    };

    TEST_F(DocumentControlSceneTest, TheActiveSceneIsListedAndOpenBeforeAnyDocOpen) {
        ASSERT_NO_FATAL_FAILURE(Start());
        const String row = Format(R"({{"dirty":false,"file":"{}","id":"scene:Main","kind":"scene","name":"Main","open":true,"path":"config/SceneConfig.xml","scope":"game"}})",
                                  _configs.GetConfigFilePath(ConfigNames::scene).View());

        EXPECT_EQ(Call("doc_list").Result().Raw(), Format(R"({{"documents":[{}]}})", row));
        EXPECT_EQ(Value("doc_get", kX), "10.0");
        EXPECT_EQ(Call("doc_open", kOpen).Result().Raw(), row);
        EXPECT_EQ(Call("doc_open", R"({"path":"config/Other.xml"})").ErrorCode(), "unknown_document");
        EXPECT_EQ(Call("doc_get", R"({"document":"scene:Other","node":"Box","path":"layer"})").ErrorCode(), "unknown_document");
    }

    /// The id, `open` and `dirty` of each row of a `doc_list` answer, as `id=open/dirty;`
    static String RowsOf(const ControlReply& reply) {
        String rows;
        const String raw(reply.Result().Raw());
        for (const StringView id : {"scene:Credits", "scene:Main", "scene:Menu"}) {
            const size_t at = raw.find(Format("\"id\":\"{}\"", id));
            if (at == String::npos) {
                continue;
            }
            // The row's fields are sorted: `dirty` comes first, `open` later, so each is read from this row's own braces
            const size_t begin = raw.rfind('{', at);
            const size_t end = raw.find('}', at);
            const String row = raw.substr(begin, end - begin);
            rows += Format("{}={}/{};", id, row.find("\"open\":true") != String::npos ? 1 : 0, row.find("\"dirty\":true") != String::npos ? 1 : 0);
        }
        return rows;
    }

    TEST_F(DocumentControlSceneTest, EveryLoadedSceneIsARowAndOnlyTheActiveOneIsOpen) {
        WriteFile(ConfigFile(), kThreeScenes);
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(RowsOf(Call("doc_list")), "scene:Credits=0/0;scene:Main=1/0;scene:Menu=0/0;");
        const ControlReply scenes = Call("doc_list", R"({"kind":"scene"})");
        EXPECT_EQ(RowsOf(scenes), "scene:Credits=0/0;scene:Main=1/0;scene:Menu=0/0;");
        EXPECT_NE(String(scenes.Result().Raw()).find(R"("path":"config/SceneConfig.xml")"), String::npos);
        EXPECT_EQ(Call("doc_list", R"({"kind":"config"})").Result().Raw(), R"({"documents":[]})") << "the filter keeps the scene kind alone";

        // The unsaved mark is the active scene's: the others have no steps of their own
        EXPECT_EQ(Value("doc_set", R"({"document":"scene:Main","node":"Box","path":"layer","value":3})"), "3");
        EXPECT_EQ(RowsOf(Call("doc_list")), "scene:Credits=0/0;scene:Main=1/1;scene:Menu=0/0;");
    }

    TEST_F(DocumentControlSceneTest, WhenTheActiveSceneChangesTheRowsSwap) {
        WriteFile(ConfigFile(), kThreeScenes);
        ASSERT_NO_FATAL_FAILURE(Start());
        _active = _manager->GetSceneByName("Menu"_intern);
        ASSERT_NE(_active, nullptr);

        EXPECT_EQ(RowsOf(Call("doc_list")), "scene:Credits=0/0;scene:Main=0/0;scene:Menu=1/0;");
    }

    TEST_F(DocumentControlSceneTest, AnInactiveSceneIsNoDocumentAndTheRefusalNamesTheRowThatSwitches) {
        WriteFile(ConfigFile(), kThreeScenes);
        ASSERT_NO_FATAL_FAILURE(Start());

        const ControlReply reply = Call("doc_get", R"({"document":"scene:Menu","node":"Box","path":"layer"})");
        EXPECT_EQ(reply.ErrorCode(), "unknown_document");
        EXPECT_NE(String(reply.ErrorMessage()).find("scene.open"), String::npos);
        EXPECT_NE(String(Call("doc_open", kOpen).Result().Raw()).find("scene:Main"), String::npos) << "the path still names the active scene";
    }

    TEST_F(DocumentControlSceneTest, AnUnknownSceneIdGetsTheGeneralRefusalWithoutTheSwitchHint) {
        WriteFile(ConfigFile(), kThreeScenes);
        ASSERT_NO_FATAL_FAILURE(Start());

        const ControlReply reply = Call("doc_get", R"({"document":"scene:Nowhere","node":"Box","path":"layer"})");

        EXPECT_EQ(reply.ErrorCode(), "unknown_document");
        EXPECT_EQ(String(reply.ErrorMessage()).find("scene.open"), String::npos);
    }

    TEST_F(DocumentControlSceneTest, WithoutAListProviderOnlyTheActiveSceneHasARow) {
        WriteFile(ConfigFile(), kThreeScenes);
        ASSERT_NO_FATAL_FAILURE(Start());
        SceneDocumentSource plain([this] { return _active; }, [] { return true; }, _history, [this] { return _provided; }, _service);

        Vector<EditorDocumentState> rows;
        plain.AppendFiles(rows);

        ASSERT_EQ(rows.size(), 1u);
        EXPECT_EQ(rows[0].id, "scene:Main");
    }

    TEST_F(DocumentControlSceneTest, WithoutASceneThereIsNoDocument) {
        ASSERT_NO_FATAL_FAILURE(Start());
        _active = nullptr;

        EXPECT_EQ(Call("doc_list").Result().Raw(), R"({"documents":[]})");
        EXPECT_EQ(Call("doc_open", kOpen).ErrorCode(), "no_scene");
        EXPECT_EQ(Call("doc_get", kX).ErrorCode(), "unknown_document");
        EXPECT_EQ(Call("doc_save", kSave).ErrorCode(), "unknown_document");
    }

    TEST_F(DocumentControlSceneTest, AnAddressReachesANodeByPathOrIdAndItsComponents) {
        ASSERT_NO_FATAL_FAILURE(Start());
        const String byId = Format(R"({{"document":"scene:Main","node":{},"path":"name"}})", Box().GetRuntimeId());

        EXPECT_EQ(Value("doc_get", byId), "\"Box\"");
        EXPECT_EQ(Value("doc_get", R"({"document":"scene:Main","node":"Box","path":"layer"})"), "0");
        EXPECT_EQ(Value("doc_get", R"({"document":"scene:Main","node":"Box/Lid","path":"name"})"), "\"Lid\"");
        EXPECT_EQ(Value("doc_get", R"({"document":"scene:Main","node":"Box","component":"QuadRendererComponent","index":0,"path":"color.g"})"), "2");

        EXPECT_EQ(Value("doc_set", R"({"document":"scene:Main","node":"Box","component":"QuadRendererComponent","path":"color.g","value":9})"), "9");
        EXPECT_EQ(Value("doc_set", kSetLayer), "3");
        EXPECT_EQ(Box().GetLayer(), 3);
    }

    TEST_F(DocumentControlSceneTest, ASnapshotTakesTheSceneANodeAComponentOrAPartOfOne) {
        ASSERT_NO_FATAL_FAILURE(Start());

        const ControlReply whole = Call("doc_snapshot", kSave);
        ASSERT_TRUE(whole.IsOk()) << whole.ErrorMessage().c_str();
        const JsonView scene = MemberOf(whole.Result(), "value");
        EXPECT_EQ(StringOf(scene, "name"), "Main");
        ASSERT_EQ(MemberOf(scene, "nodes").Size(), 1u);

        const ControlReply node = Call("doc_snapshot", R"({"document":"scene:Main","node":"Box"})");
        ASSERT_TRUE(node.IsOk()) << node.ErrorMessage().c_str();
        const JsonView box = MemberOf(node.Result(), "value");
        EXPECT_EQ(StringOf(box, "name"), "Box");
        EXPECT_EQ(MemberOf(box, "components").Size(), 4u);
        EXPECT_EQ(MemberOf(box, "children").Size(), 1u);
        EXPECT_NE(RawOf(box, "components").find("TransformComponent"), String::npos) << "a listed component says its type: " << RawOf(box, "components").c_str();

        const ControlReply component = Call("doc_snapshot", R"({"document":"scene:Main","node":"Box","component":"RectComponent"})");
        EXPECT_EQ(NumberOf(MemberOf(component.Result(), "value"), "width"), 30.0);

        EXPECT_EQ(Value("doc_snapshot", R"({"document":"scene:Main","node":"Box","component":"QuadRendererComponent","path":"color"})"), R"({"a":4,"b":3,"g":2,"r":1})");
        EXPECT_EQ(Value("doc_snapshot", R"({"document":"scene:Main","node":"Box","component":"QuadRendererComponent","path":"color.b"})"), "3");
        EXPECT_EQ(Value("doc_snapshot", R"({"document":"scene:Main","node":"Box","path":"name"})"), "\"Box\"");
    }

    TEST_F(DocumentControlSceneTest, EveryWriteIsOneStepThatAnUndoTakesBackWithTheUnsavedMark) {
        ASSERT_NO_FATAL_FAILURE(Start());

        const ControlReply set = Call("doc_set", kSetX);
        EXPECT_EQ(BoolOf(set.Result(), "dirty"), Optional<bool>(true));
        ASSERT_TRUE(Call("doc_set", R"({"document":"scene:Main","node":"Box","component":"TransformComponent","path":"x","value":88})").IsOk());
        ASSERT_TRUE(Call("doc_set", kSetEnabled).IsOk());
        ASSERT_TRUE(Call("doc_set", kSetLayer).IsOk());
        // The value held already is no step
        ASSERT_TRUE(Call("doc_set", kSetLayer).IsOk());
        ASSERT_TRUE(Call("doc_set", kSetEnabled).IsOk());

        EXPECT_EQ(_history.GetSteps().GetStepCount(), 4u);
        EXPECT_EQ(_edited, 0) << "the event of scene_set marks a change that no undo clears";

        EXPECT_EQ(_history.Undo(*_active), EditResult::Applied);
        EXPECT_EQ(Box().GetLayer(), 0);
        EXPECT_EQ(_history.Undo(*_active), EditResult::Applied);
        EXPECT_TRUE(Require(Box().GetComponent<QuadRendererComponent>()).IsEnabled());
        EXPECT_EQ(_history.Undo(*_active), EditResult::Applied);
        EXPECT_EQ(Transform().GetPosition2D().x, 77.0f);
        EXPECT_TRUE(_history.IsDirty());
        EXPECT_EQ(_history.Undo(*_active), EditResult::Applied);
        EXPECT_EQ(Transform().GetPosition2D().x, 10.0f);
        EXPECT_FALSE(_history.IsDirty());
        const ControlReply listed = Call("doc_list");
        EXPECT_NE(RawOf(listed.Result(), "documents").find("\"dirty\":false"), String::npos) << listed.Text().data();

        EXPECT_EQ(_history.Redo(*_active), EditResult::Applied);
        EXPECT_EQ(Transform().GetPosition2D().x, 77.0f);
        EXPECT_TRUE(_history.IsDirty());
    }

    TEST_F(DocumentControlSceneTest, AWriteReportsTheNodeItTouched) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_TRUE(Call("doc_set", kSetX).IsOk());
        ASSERT_TRUE(Call("doc_set", kSetLayer).IsOk());

        ASSERT_EQ(_service.Touches().Size(), 2u);
        EXPECT_EQ(_service.Touches().At(0).nodeId, Box().GetRuntimeId());
        EXPECT_EQ(_service.Touches().At(0).component, "TransformComponent");
        EXPECT_EQ(_service.Touches().At(0).field, "x");
        EXPECT_EQ(_service.Touches().At(1).nodeId, Box().GetRuntimeId());
        EXPECT_TRUE(_service.Touches().At(1).field.empty());
    }

    TEST_F(DocumentControlSceneTest, WhatASaveLeavesOutIsWrittenWithNoStep) {
        ASSERT_NO_FATAL_FAILURE(Start());
        SceneNode& spawned = Require(_active->CreateNode("Spawned"_intern, &Box()));
        spawned.AddComponent(New<TransformComponent>());

        ASSERT_TRUE(Call("doc_set", R"({"document":"scene:Main","node":"Box/Spawned","component":"TransformComponent","path":"x","value":5})").IsOk());
        ASSERT_TRUE(Call("doc_set", R"({"document":"scene:Main","node":"Box/Spawned","path":"layer","value":2})").IsOk());

        EXPECT_EQ(Require(spawned.GetComponent<TransformComponent>()).GetPosition2D().x, 5.0f);
        EXPECT_EQ(spawned.GetLayer(), 2);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_FALSE(_history.IsDirty());
    }

    TEST_F(DocumentControlSceneTest, ANameNoFileHadYetIsWrittenOnlyWhileAuthoring) {
        ASSERT_NO_FATAL_FAILURE(Start());
        const auto setFilter = [this](StringView name) {
            return Call("doc_set", Format(R"({{"document":"scene:Main","node":"Box","component":"ChangeToRandomColorDebugComponent","path":"actionFilter","value":"{}"}})", name));
        };
        const String stranger = FreshText("sceneDocumentName");
        const String tooLong = FreshText("sceneDocumentLong") + String(ReaderLimits::kMaxPoolStringBytes, 'x');

        _authoring = false;
        EXPECT_EQ(setFilter(stranger).ErrorCode(), "interning");
        _authoring = true;
        EXPECT_EQ(setFilter(tooLong).ErrorCode(), "interning");
        EXPECT_FALSE(PoolString::Find(StringView(stranger)).has_value());
        EXPECT_FALSE(PoolString::Find(StringView(tooLong)).has_value());
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);

        EXPECT_TRUE(setFilter(stranger).IsOk());
        EXPECT_TRUE(PoolString::Find(StringView(stranger)).has_value());
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u);
    }

    TEST_F(DocumentControlSceneTest, ARefusedCallSaysWhyAndRecordsNothing) {
        ASSERT_NO_FATAL_FAILURE(Start());
        const auto code = [this](StringView method, StringView members) { return String(Call(method, Format(R"({{"document":"scene:Main",{}}})", members)).ErrorCode()); };

        EXPECT_EQ(code("doc_get", R"("path":"layer")"), "invalid_params");
        EXPECT_EQ(code("doc_set", R"("path":"layer","value":1)"), "invalid_params");
        EXPECT_EQ(code("doc_snapshot", R"("path":"nodes")"), "invalid_params");
        EXPECT_EQ(code("doc_snapshot", R"("component":"TransformComponent")"), "invalid_params");
        EXPECT_EQ(code("doc_get", R"("node":"Nowhere","path":"layer")"), "node_not_found");
        EXPECT_EQ(code("doc_get", Format(R"("node":{},"path":"layer")", _active->GetRootNode().GetRuntimeId())), "node_not_found");
        EXPECT_EQ(code("doc_get", R"("node":"Box[","path":"layer")"), "node_not_found");
        EXPECT_EQ(code("doc_get", R"("node":"Box\\x","path":"layer")"), "invalid_params");
        EXPECT_EQ(code("doc_set", R"("node":"Box","component":"TransformComponent","index":1,"path":"x","value":1)"), "component_not_found");
        EXPECT_EQ(code("doc_get", R"("node":"Box","path":"components")"), "not_found");
        EXPECT_EQ(code("doc_get", R"("node":"Box","path":"")"), "invalid_path");
        EXPECT_EQ(code("doc_snapshot", R"("node":"Box","path":"children")"), "not_found");
        EXPECT_EQ(code("doc_set", R"("node":"Box","path":"name","value":"Crate")"), "read_only");
        EXPECT_EQ(code("doc_set", R"("node":"Box","path":"layer","value":2147483648)"), "out_of_range");
        EXPECT_EQ(code("doc_set", R"("node":"Box","path":"layer","value":18446744073709551615)"), "out_of_range");
        EXPECT_EQ(code("doc_set", R"("node":"Box","path":"layer","value":1.5)"), "type_mismatch");
        EXPECT_EQ(code("doc_set", R"("node":"Box","component":"TransformComponent","path":"x","value":"wide")"), "type_mismatch");
        EXPECT_EQ(code("doc_set", R"("node":"Box","component":"TransformComponent","path":"enabled","value":1)"), "type_mismatch");
        EXPECT_EQ(code("doc_set", R"("node":"Box","component":"TransformComponent","path":"nothing","value":1)"), "not_found");
        EXPECT_EQ(code("doc_snapshot", R"("node":"Box","component":"QuadRendererComponent","path":"color.nothing")"), "not_found");

        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_FALSE(_history.IsDirty());
        EXPECT_EQ(_service.Touches().Size(), 0u);
    }

    TEST_F(DocumentControlSceneTest, ASaveAfterOneWriteChangesOneLine) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_set", kSetX).IsOk());

        const ControlReply saved = Call("doc_save", kSave);

        ASSERT_TRUE(saved.IsOk()) << saved.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(saved.Result(), "file"), String(_configs.GetConfigFilePath(ConfigNames::scene).View()));
        EXPECT_EQ(RawOf(saved.Result(), "notes"), "[]");
        EXPECT_EQ(_saved, Vector<const Scene*>{_active});
        const Vector<String> changed = ChangedLines(kSceneConfig, ReadFile(ConfigFile()));
        ASSERT_EQ(changed.size(), 1u);
        EXPECT_NE(changed[0].find("x=\"77\""), String::npos) << changed[0].c_str();
    }

    TEST_F(DocumentControlSceneTest, UnderAContentOverlayTheCheckoutKeepsItsBytes) {
        ASSERT_NO_FATAL_FAILURE(Start(/*overlay=*/true));
        ASSERT_TRUE(Call("doc_set", kSetX).IsOk());

        const ControlReply saved = Call("doc_save", kSave);

        const Path copy = (_folder / "overlay" / "config" / "SceneConfig.xml").LexicallyNormal();
        ASSERT_TRUE(saved.IsOk()) << saved.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(saved.Result(), "file"), String(copy.View()));
        EXPECT_EQ(ReadFile(ConfigFile()), String(kSceneConfig));
        EXPECT_NE(ReadFile(copy).find("x=\"77\""), String::npos);
    }

    TEST_F(DocumentControlSceneTest, ASaveThatCannotWriteSaysSo) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_set", kSetX).IsOk());

        _provided = nullptr;
        EXPECT_EQ(Call("doc_save", kSave).ErrorCode(), "save_failed");

        _provided = &_configs;
        // A folder where the file was: nothing can be written there
        RemoveFileIfPresent(ConfigFile());
        MakeDirectory(ConfigFile());
        EXPECT_EQ(Call("doc_save", kSave).ErrorCode(), "save_failed");

        EXPECT_TRUE(_saved.empty());
        EXPECT_TRUE(_history.IsDirty());
        RemoveDirectory(ConfigFile());
    }

}  // namespace BECore::Tests
