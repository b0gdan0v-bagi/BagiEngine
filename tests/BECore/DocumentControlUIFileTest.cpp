// The `.ui.xml` screens as documents of the `doc_*` methods, over a content root and an overlay of the test's own.

#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControlUndo.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIDocument.h>
#include <BECore/UI/UIFileDocument.h>
#include <BECore/UI/UIFileDocumentSource.h>
#include <BECore/UI/UIScreenContent.h>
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
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kScreen = R"(<ui>
  <elements>
    <element type="UIElement" name="Hud" x="16" width="240" height="120" />
  </elements>
</ui>
)";

        constexpr const char* kScene = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes><node name="Hud"><components>
  <component type="UICanvasComponent" space="Screen" source="assets/ui/doc_control_screen.ui.xml" />
</components></node></nodes></scene></scenes></SceneManager>)";

        constexpr StringView kScreenPath = "assets/ui/doc_control_screen.ui.xml";
        constexpr StringView kOpen = R"({"path":"assets/ui/doc_control_screen.ui.xml"})";
        constexpr StringView kDocument = R"({"document":"uiDocument:assets/ui/doc_control_screen.ui.xml"})";
        constexpr StringView kGetX = R"({"document":"uiDocument:assets/ui/doc_control_screen.ui.xml","path":"elements[0].style.x.value"})";
        constexpr StringView kSetX = R"({"document":"uiDocument:assets/ui/doc_control_screen.ui.xml","path":"elements[0].style.x.value","value":40})";

    }  // namespace

    /// A screen source with a ControlService and document registries of the test's own, wired as CoreManager wires it
    class DocumentControlUIFileTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _base = AbsoluteNormalPath(TestTempDirectory("BagiEngineDocumentControlUIFileTest"));
            MakeEmptyDirectory(_base);
            WriteFile(ScreenFile(), kScreen);
        }

        void TearDown() override {
            _rowsHandle.Reset();
            _screensHandle.Reset();
            _scenes.Reset();
            CoreManager::GetResourceManager().ClearCache();
            if (!_engineLayers.empty()) {
                FileSystem& engine = CoreManager::GetFileSystem();
                engine.Unmount(MountPoints::assets);
                for (const Path& layer : _engineLayers) {
                    engine.Mount(MountPoints::assets, layer);
                }
            }
            RemoveDirectory(_base);
        }

        Path ScreenFile() const {
            return _base / "root" / "assets" / "ui" / "doc_control_screen.ui.xml";
        }

        /// With the content overlay when @p overlay. Use through ASSERT_NO_FATAL_FAILURE
        void Start(bool overlay = false) {
            _fileSystem.AddContentRoot(_base / "root");
            if (overlay) {
                ASSERT_TRUE(_fileSystem.SetContentOverlay(_base / "overlay"));
            }
            _fileSystem.Initialize();
            _screens = MakeUnique<UIFileDocumentSource>(_fileSystem, CoreManager::GetResourceManager(), [this] { return _active; });
            _screensHandle = _documents.Add(*_screens);
            _rowsHandle = _panels.Add([this](Vector<EditorDocumentState>& out) { _screens->AppendUnsaved(out); });
            RegisterDocumentControl(_service, _documents, _panels, [] { return true; });
            RegisterSceneUndoControl(_service, [this] { return _active; }, _history, {&_documents, &_panels, [] { return true; }});
        }

        /// Lets the resource loaders find the screen too, as a game whose content holds it would
        void MountForLoaders() {
            FileSystem& engine = CoreManager::GetFileSystem();
            _engineLayers = engine.GetMountLayers(MountPoints::assets);
            ASSERT_TRUE(engine.Mount(MountPoints::assets, _base / "root" / "assets"));
        }

        /// The `x` of the first element of the screen as a load gives it now
        float LoadedX() {
            const auto document = CoreManager::GetResourceManager().Load<UIDocument>(kScreenPath);
            UIScreenContent content;
            if (!document || !document->Instantiate(content) || content.elements.empty()) {
                ADD_FAILURE() << "the screen does not load";
                return 0.0f;
            }
            return content.elements.front()->style.rect.x.value;
        }

        ControlReply Call(StringView method, StringView params = {}) {
            return CallControlText(_service, 1, method, params);
        }

        /// The raw `value` of the answer, or the code of the refusal
        String Value(StringView method, StringView params) {
            const ControlReply reply = Call(method, params);
            return reply.IsOk() ? RawOf(reply.Result(), "value") : String(reply.ErrorCode());
        }

        /// `<id> <open> <dirty>` of every screen row of `doc_list`
        Vector<String> ListedScreens() {
            const ControlReply reply = Call("doc_list", R"({"kind":"uiDocument"})");
            Vector<String> rows;
            for (const JsonView item : MemberOf(reply.Result(), "documents").Items()) {
                rows.push_back(Format("{} {} {}", StringOf(item, "id"), BoolOf(item, "open").value_or(false), BoolOf(item, "dirty").value_or(false)));
            }
            return rows;
        }

        Path _base;
        FileSystem _fileSystem;
        Vector<Path> _engineLayers;  // of the engine's `assets` mount, while the test's folder is one of them
        IntrusivePtr<SceneManager> _scenes;
        Scene* _active = nullptr;  // what the provider of the source gives
        ContentDocuments _documents;
        UniquePtr<UIFileDocumentSource> _screens;
        ContentDocumentsHandle _screensHandle;
        EditorDocuments _panels;
        EditorDocumentsHandle _rowsHandle;
        SceneEditHistory _history;
        ControlService _service;
    };

    TEST_F(DocumentControlUIFileTest, TheScreenFilesAreListedAndOpenedAsTheDiskSpellsThem) {
        WriteFile(_base / "root" / "assets" / "ui" / "page.ui.html", "<div></div>");
        WriteFile(_base / "root" / "assets" / "ui" / "data.xml", "<ui />");
        WriteFile(_base / "root" / "assets" / "ui" / "broken.ui.xml", "<ui><elements>");
        ASSERT_NO_FATAL_FAILURE(Start());
        EXPECT_EQ(ListedScreens(), (Vector<String>{"uiDocument:assets/ui/broken.ui.xml false false", "uiDocument:assets/ui/doc_control_screen.ui.xml false false"}));

        const ControlReply opened = Call("doc_open", kOpen);

        ASSERT_TRUE(opened.IsOk()) << opened.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(opened.Result(), "kind"), "uiDocument");
        EXPECT_EQ(StringOf(opened.Result(), "id"), "uiDocument:assets/ui/doc_control_screen.ui.xml");
        EXPECT_EQ(StringOf(opened.Result(), "name"), kScreenPath);
        EXPECT_EQ(StringOf(opened.Result(), "path"), kScreenPath);
        EXPECT_EQ(Path(StringOf(opened.Result(), "file")), ScreenFile());
        const String stranger = Format("{}.ui.xml", FreshText("assets/ui/no_such_screen"));
        EXPECT_EQ(Call("doc_open", Format(R"({{"path":"{}"}})", stranger)).ErrorCode(), "unknown_document");
        EXPECT_FALSE(PoolString::Find(StringView(stranger)).has_value());
        EXPECT_EQ(Call("doc_open", R"({"path":"assets/ui/DOC_CONTROL_SCREEN.ui.xml"})").ErrorCode(), "unknown_document");
        EXPECT_EQ(Call("doc_open", R"({"path":"assets/ui/page.ui.html"})").ErrorCode(), "unknown_document");
        EXPECT_EQ(Call("doc_open", R"({"path":"assets/ui/data.xml"})").ErrorCode(), "unknown_document");
        // A read opens the listed file and is refused as doc_open is; neither keeps a document
        EXPECT_EQ(Call("doc_open", R"({"path":"assets/ui/broken.ui.xml"})").ErrorCode(), "not_editable");
        EXPECT_EQ(Call("doc_get", R"({"document":"uiDocument:assets/ui/broken.ui.xml","path":"elements[0].name"})").ErrorCode(), "not_editable");
        EXPECT_EQ(Call("doc_save", R"({"document":"uiDocument:assets/ui/broken.ui.xml"})").ErrorCode(), "unknown_document");
    }

    TEST_F(DocumentControlUIFileTest, AClientReadsWritesAndSavesAScreenIntoTheOverlay) {
        ASSERT_NO_FATAL_FAILURE(Start(/*overlay=*/true));
        EXPECT_EQ(Call("doc_save", kDocument).ErrorCode(), "unknown_document");
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        EXPECT_EQ(Value("doc_get", kGetX), "16.0");
        EXPECT_TRUE(_panels.Collect().empty());

        const ControlReply set = Call("doc_set", kSetX);

        ASSERT_TRUE(set.IsOk()) << set.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(set.Result(), "dirty"), Optional<bool>(true));
        EXPECT_EQ(RawOf(set.Result(), "value"), "40.0");
        const Vector<EditorDocumentState> rows = _panels.Collect();
        ASSERT_EQ(rows.size(), 1u);
        EXPECT_EQ(rows.front().id, "uiDocument:assets/ui/doc_control_screen.ui.xml");
        EXPECT_TRUE(rows.front().dirty);
        EXPECT_EQ(ListedScreens(), (Vector<String>{"uiDocument:assets/ui/doc_control_screen.ui.xml true true"}));
        const ControlReply element = Call("doc_snapshot", R"({"document":"uiDocument:assets/ui/doc_control_screen.ui.xml","path":"elements[0]"})");
        EXPECT_EQ(StringOf(MemberOf(element.Result(), "value"), "name"), "Hud");
        EXPECT_EQ(Value("doc_get", R"({"document":"uiDocument:assets/ui/doc_control_screen.ui.xml","node":"Hud","path":"elements[0].name"})"), "invalid_params");
        EXPECT_EQ(Value("doc_set", R"({"document":"uiDocument:assets/ui/doc_control_screen.ui.xml","path":"elements[0].name","value":3})"), "type_mismatch");
        EXPECT_EQ(Value("doc_get", R"({"document":"uiDocument:assets/ui/doc_control_screen.ui.xml","path":"elements[4].name"})"), "not_found");

        const ControlReply saved = Call("doc_save", kDocument);

        ASSERT_TRUE(saved.IsOk()) << saved.ErrorMessage().c_str();
        const Path copy = _base / "overlay" / "assets" / "ui" / "doc_control_screen.ui.xml";
        EXPECT_EQ(Path(StringOf(saved.Result(), "file")), copy);
        EXPECT_EQ(MemberOf(saved.Result(), "notes").Size(), 0u) << saved.Text().data();
        EXPECT_EQ(ReadFile(ScreenFile()), kScreen);
        EXPECT_EQ(ChangedLines(kScreen, ReadFile(copy)), (Vector<String>{R"(    <element type="UIElement" name="Hud" x="40" width="240" height="120" />)"}));
        EXPECT_TRUE(_panels.Collect().empty());
    }

    TEST_F(DocumentControlUIFileTest, ALoadAfterASaveReadsTheFileAndTheCanvasesThatShowItAreNamed) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_NO_FATAL_FAILURE(MountForLoaders());
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(kScene));
        _scenes = LoadTestScenes(deserializer);
        _scenes->Initialize();
        _active = _scenes->GetSceneByName("Main"_intern);
        ASSERT_NE(_active, nullptr);
        EXPECT_EQ(LoadedX(), 16.0f);
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        ASSERT_TRUE(Call("doc_set", kSetX).IsOk());
        // Nothing but a save reaches the loaders
        EXPECT_EQ(LoadedX(), 16.0f);

        const ControlReply saved = Call("doc_save", kDocument);

        ASSERT_EQ(MemberOf(saved.Result(), "notes").Size(), 1u) << saved.Text().data();
        EXPECT_NE(RawOf(saved.Result(), "notes").find("1 canvas"), String::npos) << saved.Text().data();
        EXPECT_EQ(LoadedX(), 40.0f);
        const auto canvas = Require(FindNodeBelow(_active->GetRootNode(), "Hud")).GetComponent<UICanvasComponent>();
        EXPECT_EQ(Require(canvas).GetRoot().children.front()->style.rect.x.value, 16.0f);
        // With nothing to write there is nothing to say
        EXPECT_EQ(MemberOf(Call("doc_save", kDocument).Result(), "notes").Size(), 0u);
    }

    TEST_F(DocumentControlUIFileTest, UndoAndRedoTakeBackTheWritesOfAClientAndTheRowFollows) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        const String first = Call("doc_snapshot", kDocument).Text().data();
        ASSERT_EQ(Value("doc_set", kSetX), "40.0");
        const String second = Call("doc_snapshot", kDocument).Text().data();

        const ControlReply undone = Call("undo", kDocument);

        ASSERT_TRUE(undone.IsOk()) << undone.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(undone.Result(), "applied"), Optional<int64_t>(1));
        EXPECT_EQ(BoolOf(undone.Result(), "dirty"), Optional<bool>(false));
        EXPECT_EQ(Call("doc_snapshot", kDocument).Text(), StringView(first));
        EXPECT_EQ(ListedScreens(), (Vector<String>{"uiDocument:assets/ui/doc_control_screen.ui.xml true false"}));
        EXPECT_EQ(IntOf(Call("redo", kDocument).Result(), "applied"), Optional<int64_t>(1));
        EXPECT_EQ(Call("doc_snapshot", kDocument).Text(), StringView(second));
        EXPECT_EQ(ListedScreens(), (Vector<String>{"uiDocument:assets/ui/doc_control_screen.ui.xml true true"}));
    }

    TEST_F(DocumentControlUIFileTest, AFileChangedOnDiskLeavesNothingToUndo) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        ASSERT_EQ(Value("doc_set", kSetX), "40.0");
        ASSERT_TRUE(Call("doc_save", kDocument).IsOk());
        String theirs = ReadFile(ScreenFile());
        const size_t at = theirs.find(R"(height="120")");
        ASSERT_NE(at, String::npos);
        theirs.replace(at, 12, R"(height="121")");
        WriteFile(ScreenFile(), theirs);

        EXPECT_EQ(IntOf(Call("history", kDocument).Result(), "count"), Optional<int64_t>(0));
        EXPECT_EQ(IntOf(Call("undo", kDocument).Result(), "applied"), Optional<int64_t>(0));
        EXPECT_EQ(Value("doc_get", kGetX), "40.0");
    }

    TEST_F(DocumentControlUIFileTest, APutAndTheListMethodsAreOneStepEachAndUndoTakesThemBack) {
        ASSERT_NO_FATAL_FAILURE(Start(/*overlay=*/true));
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        const String first = Call("doc_snapshot", kDocument).Text().data();

        const ControlReply inserted = Call("doc_list_insert", R"({"document":"uiDocument:assets/ui/doc_control_screen.ui.xml","path":"elements","at":0,"type":"UIElement"})");
        ASSERT_TRUE(inserted.IsOk()) << inserted.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(inserted.Result(), "at"), Optional<int64_t>(0));
        EXPECT_EQ(IntOf(inserted.Result(), "size"), Optional<int64_t>(2));
        EXPECT_EQ(BoolOf(inserted.Result(), "dirty"), Optional<bool>(true));
        const ControlReply named = Call("doc_put", R"({"document":"uiDocument:assets/ui/doc_control_screen.ui.xml","path":"elements[0].name","value":"Top"})");
        ASSERT_TRUE(named.IsOk()) << named.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(named.Result(), "changed"), Optional<bool>(true));
        const ControlReply children =
            Call("doc_put", R"({"document":"uiDocument:assets/ui/doc_control_screen.ui.xml","path":"elements[1].children","value":[{"type":"UIElement","name":"Coin","x":"3"}]})");
        ASSERT_TRUE(children.IsOk()) << children.ErrorMessage().c_str();
        const ControlReply same = Call("doc_put", R"({"document":"uiDocument:assets/ui/doc_control_screen.ui.xml","path":"elements[0].name","value":"Top"})");
        EXPECT_EQ(BoolOf(same.Result(), "changed"), Optional<bool>(false));
        const ControlReply removed = Call("doc_list_remove", R"({"document":"uiDocument:assets/ui/doc_control_screen.ui.xml","path":"elements","at":0})");
        ASSERT_TRUE(removed.IsOk()) << removed.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(removed.Result(), "size"), Optional<int64_t>(1));
        EXPECT_EQ(Value("doc_get", R"({"document":"uiDocument:assets/ui/doc_control_screen.ui.xml","path":"elements[0].children[0].name"})"), "\"Coin\"");

        // The put that changed nothing is no step: four undos, and the fifth finds nothing
        EXPECT_EQ(IntOf(Call("undo", R"({"document":"uiDocument:assets/ui/doc_control_screen.ui.xml","steps":4})").Result(), "applied"), Optional<int64_t>(4));
        EXPECT_EQ(IntOf(Call("undo", kDocument).Result(), "applied"), Optional<int64_t>(0));
        EXPECT_EQ(Call("doc_snapshot", kDocument).Text(), StringView(first));
        EXPECT_EQ(ListedScreens(), (Vector<String>{"uiDocument:assets/ui/doc_control_screen.ui.xml true false"}));
    }

    TEST_F(DocumentControlUIFileTest, ASaveOfAddedElementsWritesThemIntoTheOverlay) {
        ASSERT_NO_FATAL_FAILURE(Start(/*overlay=*/true));
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        ASSERT_TRUE(Call("doc_list_insert", R"({"document":"uiDocument:assets/ui/doc_control_screen.ui.xml","path":"elements","value":{"type":"UIElement","name":"Footer"}})").IsOk());
        ASSERT_TRUE(Call("doc_list_insert", R"({"document":"uiDocument:assets/ui/doc_control_screen.ui.xml","path":"elements[0].components","type":"UITextComponent","value":{"text":"Hi"}})").IsOk());

        const ControlReply saved = Call("doc_save", kDocument);

        ASSERT_TRUE(saved.IsOk()) << saved.ErrorMessage().c_str();
        const String copy = ReadFile(_base / "overlay" / "assets" / "ui" / "doc_control_screen.ui.xml");
        EXPECT_NE(copy.find(R"(name="Footer")"), String::npos) << copy.c_str();
        EXPECT_NE(copy.find(R"(text="Hi")"), String::npos) << copy.c_str();
        EXPECT_NE(copy.find(R"(name="Hud" x="16" width="240" height="120")"), String::npos) << copy.c_str();
        EXPECT_EQ(ReadFile(ScreenFile()), kScreen);
    }

    TEST_F(DocumentControlUIFileTest, ARefusedPutOrListEditNamesItsCodeAndLeavesNoStepAndNoMark) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        const auto call = [this](StringView method, StringView rest) {
            return String(Call(method, Format(R"({{"document":"uiDocument:assets/ui/doc_control_screen.ui.xml",{}}})", rest)).ErrorCode());
        };

        EXPECT_EQ(call("doc_list_insert", R"("path":"elements[0].name")"), "not_a_list");
        EXPECT_EQ(call("doc_list_insert", R"("path":"elements","at":9,"type":"UIElement")"), "out_of_range");
        EXPECT_EQ(call("doc_list_insert", R"("path":"elements","type":"UIWheel")"), "unknown_type");
        EXPECT_EQ(call("doc_list_insert", R"("path":"elements")"), "type_mismatch");
        EXPECT_EQ(call("doc_list_insert", R"("path":"elements","value":{"type":"UIElement","bogus":1})"), "invalid_params");
        EXPECT_EQ(
            call("doc_list_insert", R"("path":"elements","value":{"type":"UIElement","name":"Twice","components":[{"type":"UITextComponent","text":"a"},{"type":"UITextComponent","text":"b"}]})"),
            "invalid_params");
        EXPECT_EQ(call("doc_list_insert", R"("path":"elements[0].children","value":{"type":"UIElement","components":[{"type":"UITextComponent"},{"type":"UITextComponent"}]})"), "invalid_params");
        EXPECT_EQ(call("doc_list_insert", R"("path":"variants","type":"UIElement")"), "not_editable");
        EXPECT_EQ(call("doc_list_remove", R"("path":"elements","at":3)"), "out_of_range");
        EXPECT_EQ(call("doc_list_remove", R"("path":"variants","at":0)"), "not_editable");
        EXPECT_EQ(call("doc_put", R"("path":"elements[0].children","value":[{"type":"UIElement","bogus":1}])"), "invalid_params");
        EXPECT_EQ(call("doc_put", R"("path":"variants","value":[])"), "not_editable");
        EXPECT_EQ(call("doc_put", R"("path":"elements[3]","value":{})"), "out_of_range");
        EXPECT_EQ(call("doc_put", R"("path":"elements[0].name")"), "invalid_params");
        EXPECT_EQ(call("doc_put", R"("node":"Hud","path":"elements[0].name","value":"x")"), "invalid_params");

        EXPECT_EQ(ListedScreens(), (Vector<String>{"uiDocument:assets/ui/doc_control_screen.ui.xml true false"}));
        EXPECT_EQ(IntOf(Call("undo", kDocument).Result(), "applied"), Optional<int64_t>(0));
    }

    TEST_F(DocumentControlUIFileTest, ANewScreenIsMadeInTheOverlayAndTakesElements) {
        ASSERT_NO_FATAL_FAILURE(Start(/*overlay=*/true));
        const ControlReply made = Call("doc_open", R"({"path":"assets/ui/made/fresh.ui.xml","create":"screen"})");
        ASSERT_TRUE(made.IsOk()) << made.ErrorMessage().c_str();
        ASSERT_TRUE(Call("doc_list_insert", R"({"document":"uiDocument:assets/ui/made/fresh.ui.xml","path":"elements","type":"UIElement","value":{"name":"Hud"}})").IsOk());
        ASSERT_TRUE(Call("doc_save", R"({"document":"uiDocument:assets/ui/made/fresh.ui.xml"})").IsOk());

        UIScreenContent content;
        const Path file = _base / "overlay" / "assets" / "ui" / "made" / "fresh.ui.xml";
        EXPECT_TRUE(ReadScreenText(ReadFile(file), content).empty());
        ASSERT_EQ(content.elements.size(), 1u);
        EXPECT_FALSE(IsFile(_base / "root" / "assets" / "ui" / "made" / "fresh.ui.xml"));
    }

    TEST_F(DocumentControlUIFileTest, ARefusedCreateWritesNothing) {
        ASSERT_NO_FATAL_FAILURE(Start());
        const String before = ReadFile(ScreenFile());
        for (const StringView params : {
                 StringView(R"({"path":"assets/ui/doc_control_screen.ui.xml","create":"screen"})"),  // a layer holds it
                 StringView(R"({"path":"assets/ui/new.xml","create":"screen"})"), StringView(R"({"path":"config/new.ui.xml","create":"screen"})"),
                 StringView(R"({"path":"assets/ui/../new.ui.xml","create":"screen"})"), StringView(R"({"path":"assets/ui/new.ui.xml","create":"scene"})"),
                 StringView(R"({"path":"assets/ui/con.ui.xml","create":"screen"})"),  // a Windows device
             }) {
            EXPECT_EQ(Call("doc_open", params).ErrorCode(), ControlErrors::kInvalidParams) << String(params).c_str();
        }
        EXPECT_EQ(ReadFile(ScreenFile()), before);
        EXPECT_FALSE(IsFile(_base / "root" / "assets" / "ui" / "new.ui.xml"));
    }

    TEST_F(DocumentControlUIFileTest, ACleanOpenScreenIsClosedAndOneWithUnsavedEditsIsNot) {
        ASSERT_NO_FATAL_FAILURE(Start(/*overlay=*/true));
        constexpr StringView kId = "uiDocument:assets/ui/doc_control_screen.ui.xml";
        EXPECT_FALSE(_documents.Close(kId));
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        ASSERT_EQ(Value("doc_set", kSetX), "40.0");
        EXPECT_FALSE(_documents.Close(kId));
        EXPECT_EQ(ListedScreens(), (Vector<String>{Format("{} true true", kId)}));
        EXPECT_EQ(Value("doc_get", kGetX), "40.0");
        ASSERT_TRUE(Call("doc_save", kDocument).IsOk());
        ASSERT_EQ(IntOf(Call("history", kDocument).Result(), "count"), Optional<int64_t>(1));

        EXPECT_TRUE(_documents.Close(kId));

        EXPECT_EQ(ListedScreens(), (Vector<String>{Format("{} false false", kId)}));
        EXPECT_EQ(Call("doc_save", kDocument).ErrorCode(), "unknown_document");
        EXPECT_FALSE(_documents.Close(kId));
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        EXPECT_EQ(Value("doc_get", kGetX), "40.0");
        EXPECT_EQ(IntOf(Call("history", kDocument).Result(), "count"), Optional<int64_t>(0));
    }

}  // namespace BECore::Tests
