// The node files as documents of the `doc_*` methods, beside the configs of the Config Editor, over a content root and an overlay of the test's own.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/NodeFileSync.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileDocumentSource.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneControlUndo.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/DocumentControl.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kSceneConfig = R"(<SceneManager contentVersion="{}">
  <scenes>
    <scene type="Scene" name="Main">
      <nodes>
        <node ref="nodes/Box" />
      </nodes>
    </scene>
  </scenes>
</SceneManager>
)";

        constexpr const char* kNode = R"(<node name="Box" contentVersion="{}">
  <components>
    <!-- where it is -->
    <component type="TransformComponent" x="10" y="20" />
  </components>
  <children>
    <node name="Lid" />
  </children>
</node>
)";

        constexpr const char* kSkeletonNode = R"(<node name="Box" contentVersion="{}">
  <components>
    <!-- where it is -->
    <component type="TransformComponent" x="10" y="20" />
    <component type="SkeletonComponent" speed="2" />
  </components>
</node>
)";

        constexpr StringView kOpen = R"({"path":"config/nodes/Box.xml"})";
        constexpr StringView kDocument = R"({"document":"nodeFile:nodes/Box"})";
        constexpr StringView kGetX = R"({"document":"nodeFile:nodes/Box","component":"TransformComponent","path":"x"})";
        constexpr StringView kSetX = R"({"document":"nodeFile:nodes/Box","component":"TransformComponent","path":"x","value":77})";

    }  // namespace

    /// A source that keeps the default Close: a document the scene or the sprite library owns is not the caller's to close
    class FixedDocumentSource final : public ContentDocumentSource {
    public:
        explicit FixedDocumentSource(ContentDocument& document) : _document(document) {}

        [[nodiscard]] EditorDocumentKind GetKind() const override {
            return EditorDocumentKind::Scene;
        }

        void AppendFiles(Vector<EditorDocumentState>& /*out*/) override {}

        void AppendNewKinds(Vector<NewContentKind>& /*out*/) override {}

        [[nodiscard]] std::expected<ContentDocument*, ControlError> Open(StringView /*path*/) override {
            return &_document;
        }

        [[nodiscard]] ContentDocument* Find(StringView /*id*/) override {
            return &_document;
        }

    private:
        ContentDocument& _document;
    };

    /// A node file source with a ControlService and document registries of the test's own, wired as CoreManager wires it. Beside the source of the
    /// Config Editor, which is there only with the editor: ConfigDocumentControlTest
    class DocumentControlNodeFileTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _base = TestTempDirectory("BagiEngineDocumentControlNodeFileTest");
            MakeEmptyDirectory(_base);
            _original = Format(kNode, kContentVersion);
            WriteFile(NodeFile(), _original);
            WriteFile(_base / "root" / "config" / "SceneConfig.xml", Format(kSceneConfig, kContentVersion));
            MakeDirectory(_base / "root" / "assets");
        }

        void TearDown() override {
            CoreManager::GetPlaySession().Reset();
            EngineEnvironment::UseSceneManager({});
            _rowsHandle.Reset();
            _nodesHandle.Reset();
            _scenes.Reset();
            RemoveDirectory(_base);
        }

        Path NodeFile() const {
            return _base / "root" / "config" / "nodes" / "Box.xml";
        }

        /// With the content overlay when @p overlay. Use through ASSERT_NO_FATAL_FAILURE
        void Start(bool overlay = false) {
            _fileSystem.AddContentRoot(_base / "root");
            if (overlay) {
                ASSERT_TRUE(_fileSystem.SetContentOverlay(_base / "overlay"));
            }
            _fileSystem.Initialize();
            _manager.Initialize();
            _nodes = MakeUnique<NodeFileDocumentSource>(_fileSystem, [this] { return &_manager; }, [this] { return _active; });
            _nodesHandle = _documents.Add(*_nodes);
            _rowsHandle = _panels.Add([this](Vector<EditorDocumentState>& out) { _nodes->AppendUnsaved(out); });
            RegisterDocumentControl(_service, _documents, _panels, [] { return true; });
            RegisterSceneUndoControl(_service, [this] { return _active; }, _history, {&_documents, &_panels, [] { return true; }});
        }

        ControlReply Call(StringView method, StringView params = {}) {
            return CallControlText(_service, 1, method, params);
        }

        /// The raw `value` of the answer, or the code of the refusal
        String Value(StringView method, StringView params) {
            const ControlReply reply = Call(method, params);
            return reply.IsOk() ? RawOf(reply.Result(), "value") : String(reply.ErrorCode());
        }

        /// `<id> <open> <dirty>` of every node file row of `doc_list`
        Vector<String> ListedNodes() {
            const ControlReply reply = Call("doc_list", R"({"kind":"nodeFile"})");
            Vector<String> rows;
            for (const JsonView item : MemberOf(reply.Result(), "documents").Items()) {
                rows.push_back(Format("{} {} {}", StringOf(item, "id"), BoolOf(item, "open").value_or(false), BoolOf(item, "dirty").value_or(false)));
            }
            return rows;
        }

        /// The ids of the rows of `editor_state` that are unsaved
        Vector<String> DirtyRows() const {
            Vector<String> ids;
            for (const EditorDocumentState& row : _panels.Collect()) {
                if (row.dirty) {
                    ids.push_back(row.id);
                }
            }
            return ids;
        }

        Path _base;
        String _original;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        IntrusivePtr<SceneManager> _scenes;
        Scene* _active = nullptr;  // what the provider of the source gives
        ContentDocuments _documents;
        UniquePtr<NodeFileDocumentSource> _nodes;
        ContentDocumentsHandle _nodesHandle;
        EditorDocuments _panels;
        EditorDocumentsHandle _rowsHandle;
        SceneEditHistory _history;
        ControlService _service;
    };

    TEST_F(DocumentControlNodeFileTest, TheListHoldsTheNodeFilesOfTheConfigsAndTheOpenDocuments) {
        ASSERT_NO_FATAL_FAILURE(Start());
        EXPECT_EQ(ListedNodes(), (Vector<String>{"nodeFile:nodes/Box false false"}));

        // Made after the start: the config manager does not know it
        WriteFile(_base / "root" / "config" / "nodes" / "Late.xml", _original);
        const ControlReply opened = Call("doc_open", R"({"path":"config/nodes/Late.xml"})");

        ASSERT_TRUE(opened.IsOk()) << opened.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(opened.Result(), "id"), "nodeFile:nodes/Late");
        EXPECT_EQ(StringOf(opened.Result(), "name"), "nodes/Late");
        EXPECT_EQ(StringOf(opened.Result(), "path"), "config/nodes/Late.xml");
        EXPECT_EQ(ListedNodes(), (Vector<String>{"nodeFile:nodes/Box false false", "nodeFile:nodes/Late true false"}));
    }

    TEST_F(DocumentControlNodeFileTest, AClientReadsWritesAndSavesANodeFileWithOneEditorStateRow) {
        ASSERT_NO_FATAL_FAILURE(Start(/*overlay=*/true));
        // The row the Scene Editor adds for rects that wait for the same file
        EditorDocumentsHandle pending = _panels.Add([this](Vector<EditorDocumentState>& out) { out.push_back(MakeNodeFileDocument(_fileSystem, "nodes/Box"_intern)); });
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        EXPECT_EQ(Value("doc_get", kGetX), "10.0");

        const ControlReply set = Call("doc_set", kSetX);

        ASSERT_TRUE(set.IsOk()) << set.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(set.Result(), "dirty"), Optional<bool>(true));
        EXPECT_EQ(DirtyRows(), (Vector<String>{"nodeFile:nodes/Box"}));
        EXPECT_EQ(_panels.Collect().size(), 1u);
        EXPECT_EQ(ListedNodes(), (Vector<String>{"nodeFile:nodes/Box true true"}));
        EXPECT_EQ(Value("doc_set", R"({"document":"nodeFile:nodes/Box","node":"Lid","path":"layer","value":3})"), "3");
        const ControlReply lid = Call("doc_snapshot", R"({"document":"nodeFile:nodes/Box","node":"Lid"})");
        EXPECT_EQ(NumberOf(MemberOf(lid.Result(), "value"), "layer"), 3.0);
        const ControlReply whole = Call("doc_snapshot", kDocument);
        EXPECT_EQ(StringOf(MemberOf(whole.Result(), "value"), "name"), "Box");
        // Opening it again keeps the edits
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        EXPECT_EQ(Value("doc_get", kGetX), "77.0");

        const ControlReply saved = Call("doc_save", kDocument);

        ASSERT_TRUE(saved.IsOk()) << saved.ErrorMessage().c_str();
        const Path copy = _base / "overlay" / "config" / "nodes" / "Box.xml";
        EXPECT_EQ(Path(StringOf(saved.Result(), "file")), copy);
        EXPECT_EQ(MemberOf(saved.Result(), "notes").Size(), 0u) << saved.Text().data();
        EXPECT_EQ(ReadFile(NodeFile()), _original);
        EXPECT_EQ(ChangedLines(_original, ReadFile(copy)), (Vector<String>{R"(    <component type="TransformComponent" x="77" y="20" />)", R"(    <node name="Lid" layer="3" />)"}));
        // The rects that wait for the file are not the document's to write
        EXPECT_EQ(DirtyRows(), (Vector<String>{"nodeFile:nodes/Box"}));
        pending.Reset();
        EXPECT_EQ(ListedNodes(), (Vector<String>{"nodeFile:nodes/Box true false"}));
    }

    TEST_F(DocumentControlNodeFileTest, ASaveSaysThatTheInstancesOfTheActiveSceneKeepTheOldValues) {
        ASSERT_NO_FATAL_FAILURE(Start());
        _scenes = LoadSceneManager(_manager.GetConfig(ConfigNames::scene), MakeFileSystemNodeLoader(_fileSystem));
        _scenes->Initialize();
        _active = _scenes->GetSceneByName("Main"_intern);
        ASSERT_NE(_active, nullptr);
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        ASSERT_TRUE(Call("doc_set", kSetX).IsOk());

        const ControlReply saved = Call("doc_save", kDocument);

        ASSERT_EQ(MemberOf(saved.Result(), "notes").Size(), 1u) << saved.Text().data();
        EXPECT_NE(RawOf(saved.Result(), "notes").find("1 instance"), String::npos) << saved.Text().data();
        SceneNode& instance = Require(FindNodeBelow(_active->GetRootNode(), "Box"));
        EXPECT_EQ(Require(instance.GetComponent<TransformComponent>()).GetPosition2D().x, 10.0f);
        // With nothing to write there is nothing to say
        EXPECT_EQ(MemberOf(Call("doc_save", kDocument).Result(), "notes").Size(), 0u);
    }

    TEST_F(DocumentControlNodeFileTest, ASceneSaveRightAfterADocumentSaveWritesNoOverrideAndTheInstanceTakesTheValue) {
        ASSERT_NO_FATAL_FAILURE(Start());
        NodeFileImages images(_fileSystem);
        NodeFileSync sync(images);
        _scenes = LoadSceneManager(_manager.GetConfig(ConfigNames::scene), images.MakeLoader());
        _scenes->Initialize();
        _active = _scenes->GetSceneByName("Main"_intern);
        ASSERT_NE(_active, nullptr);
        EngineEnvironment::UseSceneManager(_scenes);
        CoreManager::GetPlaySession().BeginEditing();
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        ASSERT_TRUE(Call("doc_set", kSetX).IsOk());
        const ControlReply saved = Call("doc_save", kDocument);
        // The instances take it at once: there is nothing to warn about
        EXPECT_EQ(MemberOf(saved.Result(), "notes").Size(), 0u) << saved.Text().data();

        ASSERT_TRUE(SaveSceneToConfig(_manager, *_active, images.MakeLoader()).has_value());

        EXPECT_NE(ReadFile(_base / "root" / "config" / "SceneConfig.xml").find(R"(<node ref="nodes/Box" />)"), String::npos);
        EXPECT_EQ(sync.Apply(), 1u);
        SceneNode& instance = Require(FindNodeBelow(_active->GetRootNode(), "Box"));
        EXPECT_EQ(Require(instance.GetComponent<TransformComponent>()).GetPosition2D().x, 77.0f);
    }

    TEST_F(DocumentControlNodeFileTest, WhatDoesNotOpenOrIsNotThereSaysWhy) {
        ASSERT_NO_FATAL_FAILURE(Start());
        WriteFile(_base / "root" / "config" / "nodes" / "Broken.xml", "<node name=\"Broken\">");
        WriteFile(_base / "root" / "config" / "nodes" / "Old.xml", "<node name=\"Old\" />");
        const String stranger = FreshText("nodes/NoSuchNode");

        EXPECT_EQ(Call("doc_open", Format(R"({{"path":"config/{}.xml"}})", stranger)).ErrorCode(), "unknown_document");
        EXPECT_FALSE(PoolString::Find(StringView(stranger)).has_value());
        // Another spelling than the disk's, which a file system that ignores case would find
        EXPECT_EQ(Call("doc_open", R"({"path":"config/nodes/BOX.xml"})").ErrorCode(), "unknown_document");
        EXPECT_EQ(Call("doc_open", R"({"path":"config/nodes/Broken.xml"})").ErrorCode(), "not_editable");
        const ControlReply old = Call("doc_open", R"({"path":"config/nodes/Old.xml"})");
        EXPECT_EQ(old.ErrorCode(), "not_editable");
        EXPECT_NE(old.ErrorMessage().find("content version"), String::npos) << old.ErrorMessage().c_str();
        // A refused open keeps no document, and a file made after the start is not listed, so a read opens none
        EXPECT_EQ(Call("doc_get", R"({"document":"nodeFile:nodes/Old","path":"layer"})").ErrorCode(), "unknown_document");
        EXPECT_EQ(Call("doc_save", kDocument).ErrorCode(), "unknown_document");

        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        EXPECT_EQ(Value("doc_get", R"({"document":"nodeFile:nodes/Box","node":5,"path":"layer"})"), "invalid_params");
        EXPECT_EQ(Value("doc_get", R"({"document":"nodeFile:nodes/Box","node":"Nobody","path":"layer"})"), "node_not_found");
        EXPECT_EQ(Value("doc_set", R"({"document":"nodeFile:nodes/Box","path":"name","value":"Chest"})"), "read_only");
        WriteFile(NodeFile(), "<node");
        EXPECT_EQ(Value("doc_get", kGetX), "not_editable");
    }

    TEST_F(DocumentControlNodeFileTest, UndoAndRedoTakeBackTheWritesOfAClientAndTheRowFollows) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        const String first = Call("doc_snapshot", kDocument).Text().data();
        ASSERT_EQ(Value("doc_set", kSetX), "77.0");
        const String second = Call("doc_snapshot", kDocument).Text().data();

        const ControlReply undone = Call("undo", kDocument);

        ASSERT_TRUE(undone.IsOk()) << undone.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(undone.Result(), "applied"), Optional<int64_t>(1));
        EXPECT_EQ(BoolOf(undone.Result(), "dirty"), Optional<bool>(false));
        EXPECT_EQ(Call("doc_snapshot", kDocument).Text(), StringView(first));
        EXPECT_EQ(ListedNodes(), (Vector<String>{"nodeFile:nodes/Box true false"}));
        EXPECT_TRUE(DirtyRows().empty());
        const ControlReply redone = Call("redo", kDocument);
        EXPECT_EQ(IntOf(redone.Result(), "applied"), Optional<int64_t>(1));
        EXPECT_EQ(Call("doc_snapshot", kDocument).Text(), StringView(second));
        EXPECT_EQ(DirtyRows(), (Vector<String>{"nodeFile:nodes/Box"}));
    }

    TEST_F(DocumentControlNodeFileTest, ASaveMarksTheSavedPointOfTheHistory) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        ASSERT_EQ(Value("doc_set", kSetX), "77.0");

        ASSERT_TRUE(Call("doc_save", kDocument).IsOk());

        const ControlReply history = Call("history", kDocument);
        EXPECT_EQ(IntOf(history.Result(), "position"), Optional<int64_t>(1));
        EXPECT_EQ(IntOf(history.Result(), "saved"), Optional<int64_t>(1));
        EXPECT_EQ(BoolOf(Call("undo", kDocument).Result(), "dirty"), Optional<bool>(true));
    }

    TEST_F(DocumentControlNodeFileTest, ASaveThatRemovedANestedReferenceKeepsTheStepThatBringsItBack) {
        WriteFile(_base / "root" / "config" / "nodes" / "Badge.xml", Format(R"(<node name="Badge" contentVersion="{}" />)", kContentVersion));
        _original = Format(R"(<node name="Box" contentVersion="{}">
  <children>
    <node ref="nodes/Badge" />
  </children>
</node>
)",
                           kContentVersion);
        WriteFile(NodeFile(), _original);
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        ASSERT_TRUE(Call("doc_list_remove", R"({"document":"nodeFile:nodes/Box","path":"children","at":0})").IsOk());
        ASSERT_TRUE(Call("doc_save", kDocument).IsOk());
        ASSERT_EQ(ReadFile(NodeFile()).find("nodes/Badge"), String::npos);

        const ControlReply undone = Call("undo", kDocument);

        EXPECT_EQ(IntOf(undone.Result(), "applied"), Optional<int64_t>(1));
        EXPECT_EQ(Value("doc_get", R"({"document":"nodeFile:nodes/Box","node":"Badge","path":"layer"})"), "0");
    }

    TEST_F(DocumentControlNodeFileTest, AFileChangedOnDiskLeavesNothingToUndo) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        ASSERT_EQ(Value("doc_set", kSetX), "77.0");
        ASSERT_TRUE(Call("doc_save", kDocument).IsOk());
        String theirs = ReadFile(NodeFile());
        const size_t at = theirs.find(R"(y="20")");
        ASSERT_NE(at, String::npos);
        theirs.replace(at, 6, R"(y="21")");
        WriteFile(NodeFile(), theirs);

        const ControlReply history = Call("history", kDocument);
        const ControlReply undone = Call("undo", kDocument);

        EXPECT_EQ(IntOf(history.Result(), "count"), Optional<int64_t>(0));
        EXPECT_EQ(IntOf(undone.Result(), "applied"), Optional<int64_t>(0));
        EXPECT_EQ(Value("doc_get", kGetX), "77.0");
        RemoveFileIfPresent(NodeFile());
        EXPECT_EQ(Call("history", kDocument).ErrorCode(), "not_editable");
    }

    TEST_F(DocumentControlNodeFileTest, APutAndTheListMethodsEditAComponentOfTheNodeAsOneStepEachAndASaveWritesThemWithTheCommentsOfTheFile) {
        _original = Format(kSkeletonNode, kContentVersion);
        WriteFile(NodeFile(), _original);
        ASSERT_NO_FATAL_FAILURE(Start(/*overlay=*/true));
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        const auto edit = [this](StringView method, StringView rest) { return Call(method, Format(R"({{"document":"nodeFile:nodes/Box","component":"SkeletonComponent",{}}})", rest)); };

        const ControlReply inserted = edit("doc_list_insert", R"("path":"layers")");
        ASSERT_TRUE(inserted.IsOk()) << inserted.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(inserted.Result(), "size"), Optional<int64_t>(1));
        EXPECT_EQ(BoolOf(inserted.Result(), "dirty"), Optional<bool>(true));
        const ControlReply put = edit("doc_put", R"("path":"layers","value":[{"name":"upper"},{"name":"lower","weight":0.5}])");
        ASSERT_TRUE(put.IsOk()) << put.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(put.Result(), "changed"), Optional<bool>(true));
        EXPECT_EQ(BoolOf(edit("doc_put", R"("path":"layers","value":[{"name":"upper"},{"name":"lower","weight":0.5}])").Result(), "changed"), Optional<bool>(false));
        const ControlReply removed = edit("doc_list_remove", R"("path":"layers","at":0)");
        ASSERT_TRUE(removed.IsOk()) << removed.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(removed.Result(), "size"), Optional<int64_t>(1));
        EXPECT_EQ(Value("doc_get", R"({"document":"nodeFile:nodes/Box","component":"SkeletonComponent","path":"layers[0].name"})"), "\"lower\"");

        EXPECT_EQ(String(edit("doc_list_insert", R"("path":"speed")").ErrorCode()), "not_a_list");
        EXPECT_EQ(String(edit("doc_list_remove", R"("path":"layers","at":5)").ErrorCode()), "out_of_range");
        EXPECT_EQ(String(edit("doc_put", R"("path":"layers","value":[{"bogus":1}])").ErrorCode()), "invalid_params");
        EXPECT_EQ(String(edit("doc_put", R"("path":"state","value":[])").ErrorCode()), "read_only");
        EXPECT_EQ(String(edit("doc_put", R"("path":"layers[0]","value":{})").ErrorCode()), "type_mismatch");

        // Each is a step of the document that `undo` with its id takes back: the remove, the put, the insert
        EXPECT_EQ(IntOf(Call("undo", R"({"document":"nodeFile:nodes/Box","steps":3})").Result(), "applied"), Optional<int64_t>(3));
        EXPECT_EQ(String(Call("doc_get", R"({"document":"nodeFile:nodes/Box","component":"SkeletonComponent","path":"layers[0].name"})").ErrorCode()), "not_found");
        EXPECT_TRUE(DirtyRows().empty());

        ASSERT_TRUE(edit("doc_put", R"("path":"layers","value":[{"name":"upper","clip":"wave"}])").IsOk());
        const ControlReply saved = Call("doc_save", kDocument);
        ASSERT_TRUE(saved.IsOk()) << saved.ErrorMessage().c_str();
        const String copy = ReadFile(_base / "overlay" / "config" / "nodes" / "Box.xml");
        EXPECT_NE(copy.find("<!-- where it is -->"), String::npos) << copy.c_str();
        EXPECT_NE(copy.find(R"(clip="wave")"), String::npos) << copy.c_str();
    }

    TEST_F(DocumentControlNodeFileTest, TheListMethodsAddAndTakeOutTheComponentsAndChildrenOfANodeBelowTheFileNodeAndAnUndoTakesEachBack) {
        ASSERT_NO_FATAL_FAILURE(Start(/*overlay=*/true));
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        const auto call = [this](StringView method, StringView rest) { return Call(method, Format(R"({{"document":"nodeFile:nodes/Box",{}}})", rest)); };

        const ControlReply component = call("doc_list_insert", R"("node":"Lid","path":"components","type":"RectComponent","value":{"width":7})");
        ASSERT_TRUE(component.IsOk()) << component.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(component.Result(), "at"), Optional<int64_t>(0));
        EXPECT_EQ(IntOf(component.Result(), "size"), Optional<int64_t>(1));
        const ControlReply child = call("doc_list_insert", R"("path":"children","at":0,"value":{"name":"Hinge","layer":2})");
        ASSERT_TRUE(child.IsOk()) << child.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(child.Result(), "size"), Optional<int64_t>(2));
        EXPECT_EQ(Value("doc_get", R"({"document":"nodeFile:nodes/Box","node":"Lid","component":"RectComponent","path":"width"})"), "7.0");
        EXPECT_EQ(DirtyRows(), (Vector<String>{"nodeFile:nodes/Box"}));

        EXPECT_EQ(String(call("doc_list_insert", R"("node":"Lid","path":"components","type":"RectComponent")").ErrorCode()), "component_exists");
        EXPECT_EQ(String(call("doc_list_insert", R"("path":"children","value":{"layer":1})").ErrorCode()), "invalid_params");
        EXPECT_EQ(String(call("doc_list_insert", R"("path":"children","value":{"name":"Deep","children":[]})").ErrorCode()), "invalid_params");
        EXPECT_EQ(String(call("doc_list_insert", R"("path":"components","type":"NoSuchComponent")").ErrorCode()), "unknown_type");
        EXPECT_EQ(String(call("doc_list_insert", R"("path":"children","at":7,"value":{"name":"X"})").ErrorCode()), "out_of_range");
        EXPECT_EQ(String(call("doc_list_remove", R"("path":"children","at":7)").ErrorCode()), "out_of_range");
        EXPECT_EQ(String(call("doc_list_insert", R"("path":"elements")").ErrorCode()), "not_editable");

        const ControlReply removed = call("doc_list_remove", R"("path":"children","at":1)");
        ASSERT_TRUE(removed.IsOk()) << removed.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(removed.Result(), "size"), Optional<int64_t>(1));
        EXPECT_EQ(String(call("doc_get", R"("node":"Lid","path":"layer")").ErrorCode()), "node_not_found");

        EXPECT_EQ(IntOf(Call("undo", R"({"document":"nodeFile:nodes/Box","steps":3})").Result(), "applied"), Optional<int64_t>(3));
        EXPECT_TRUE(DirtyRows().empty());
        ASSERT_TRUE(call("doc_list_insert", R"("path":"children","value":{"name":"Hinge"})").IsOk());
        ASSERT_TRUE(Call("doc_save", kDocument).IsOk());
        const String copy = ReadFile(_base / "overlay" / "config" / "nodes" / "Box.xml");
        EXPECT_NE(copy.find(R"(name="Hinge")"), String::npos) << copy.c_str();
        EXPECT_NE(copy.find("<!-- where it is -->"), String::npos) << copy.c_str();
    }

    TEST_F(DocumentControlNodeFileTest, ACleanOpenDocumentIsClosedAndOpensAgainWithNoHistory) {
        ASSERT_NO_FATAL_FAILURE(Start(/*overlay=*/true));
        EXPECT_FALSE(_documents.Close("nodeFile:nodes/Box"));
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        ASSERT_EQ(Value("doc_set", kSetX), "77.0");
        ASSERT_TRUE(Call("doc_save", kDocument).IsOk());
        ASSERT_EQ(IntOf(Call("history", kDocument).Result(), "count"), Optional<int64_t>(1));

        EXPECT_TRUE(_documents.Close("nodeFile:nodes/Box"));

        EXPECT_EQ(ListedNodes(), (Vector<String>{"nodeFile:nodes/Box false false"}));
        EXPECT_EQ(Call("doc_save", kDocument).ErrorCode(), "unknown_document");
        EXPECT_EQ(_documents.Find("nodeFile:nodes/Box"), nullptr);
        EXPECT_FALSE(_documents.Close("nodeFile:nodes/Box"));
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        EXPECT_EQ(Value("doc_get", kGetX), "77.0");
        EXPECT_EQ(IntOf(Call("history", kDocument).Result(), "count"), Optional<int64_t>(0));
    }

    TEST_F(DocumentControlNodeFileTest, ADocumentWithUnsavedEditsIsNotClosed) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        ASSERT_EQ(Value("doc_set", kSetX), "77.0");

        EXPECT_FALSE(_documents.Close("nodeFile:nodes/Box"));

        EXPECT_EQ(ListedNodes(), (Vector<String>{"nodeFile:nodes/Box true true"}));
        EXPECT_EQ(Value("doc_get", kGetX), "77.0");
        EXPECT_EQ(DirtyRows(), (Vector<String>{"nodeFile:nodes/Box"}));
        // Not an id of this kind, and an id of another kind
        EXPECT_FALSE(_documents.Close("Box"));
        EXPECT_FALSE(_documents.Close("material:nodes/Box"));
    }

    TEST_F(DocumentControlNodeFileTest, ASourceWithoutACloseKeepsItsDocumentAndTheNextSourceIsAsked) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        ContentDocument* const open = _documents.Find("nodeFile:nodes/Box");
        ASSERT_NE(open, nullptr);
        ContentDocuments others;
        FixedDocumentSource fixed(*open);
        const ContentDocumentsHandle handle = others.Add(fixed);
        EXPECT_FALSE(others.Close("scene:Main"));
        EXPECT_EQ(others.Find("scene:Main"), open);

        const ContentDocumentsHandle both = others.Add(*_nodes);

        EXPECT_TRUE(others.Close("nodeFile:nodes/Box"));
        EXPECT_EQ(_documents.Find("nodeFile:nodes/Box"), nullptr);
    }

    TEST_F(DocumentControlNodeFileTest, ANodeFileMadeFromNothingIsAnOpenEmptyNodeOfItsName) {
        ASSERT_NO_FATAL_FAILURE(Start(/*overlay=*/true));

        const ControlReply made = Call("doc_open", R"({"path":"config/nodes/hud/Panel.xml","create":"node"})");

        ASSERT_TRUE(made.IsOk()) << made.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(made.Result(), "id"), "nodeFile:nodes/hud/Panel");
        const String text = ReadFile(_base / "overlay" / "config" / "nodes" / "hud" / "Panel.xml");
        EXPECT_NE(text.find(Format(R"(<node name="Panel" contentVersion="{}")", kContentVersion)), String::npos) << text.c_str();
        EXPECT_TRUE(Call("doc_list_insert", R"({"document":"nodeFile:nodes/hud/Panel","path":"components","type":"TransformComponent"})").IsOk());

        for (const StringView params : {
                 StringView(R"({"path":"config/nodes/Box.xml","create":"node"})"),
                 StringView(R"({"path":"config/nodes/hud/Panel.xml","create":"node"})"),
                 StringView(R"({"path":"config/Loose.xml","create":"node"})"),
                 StringView(R"({"path":"config/nodes/a b.xml","create":"node"})"),
             }) {
            EXPECT_EQ(Call("doc_open", params).ErrorCode(), "invalid_params") << String(params).c_str();
        }
        EXPECT_EQ(ReadFile(NodeFile()), _original);
        EXPECT_FALSE(IsFile(_base / "root" / "config" / "Loose.xml"));
    }

    TEST_F(DocumentControlNodeFileTest, AListWithATextThatHoldsANulIsRefusedAndNothingChanges) {
        _original = Format(kSkeletonNode, kContentVersion);
        WriteFile(NodeFile(), _original);
        ASSERT_NO_FATAL_FAILURE(Start(/*overlay=*/true));
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        constexpr StringView kRead = R"({"document":"nodeFile:nodes/Box","component":"SkeletonComponent","path":"layers"})";
        const auto edit = [this](StringView method, StringView rest) {
            return Call(method, Format(R"({{"document":"nodeFile:nodes/Box","component":"SkeletonComponent","path":"layers",{}}})", rest));
        };
        const ControlReply first = edit("doc_put", R"("value":[{"name":"upper"}])");
        ASSERT_TRUE(first.IsOk()) << first.ErrorMessage().c_str();
        const String before(Call("doc_get", kRead).Text());

        EXPECT_EQ(edit("doc_put", R"("value":[{"name":"up\u0000per"}])").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("doc_list_insert", R"({"document":"nodeFile:nodes/Box","path":"children","value":{"name":"Hi\u0000nge"}})").ErrorCode(), "invalid_params");
        EXPECT_EQ(String(Call("doc_get", kRead).Text()), before);
    }

}  // namespace BECore::Tests
