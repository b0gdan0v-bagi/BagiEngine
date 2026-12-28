// The sprite library through the `doc_*` control methods (Widgets/TextureEditor/SpriteLibraryDocument).

#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/SceneControlUndo.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/DocumentControl.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/TextureEditor/SpriteLibraryPanelModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        const PoolString kLibraryConfig = "TextureLibrary"_intern;
        const PoolString kQueen = "queen"_intern;

        /// As the engine's writer lays a library out, so that a save may change the edited lines alone. `rook` is packed
        constexpr StringView kLibraryText = R"(<?xml version="1.0"?>
<TextureLibrary>
  <!-- The pieces -->
  <sprites>
    <sprite name="queen" texturePath="assets/queen.png">
      <srcRect x="0" y="0" w="8" h="8" />
    </sprite>
    <sprite name="rook" texturePath="assets/atlases/pieces.png">
      <srcRect x="1" y="2" w="3" h="4" />
      <atlas name="pieces">
        <source texturePath="assets/rook.png">
          <rect x="0" y="0" w="3" h="4" />
        </source>
      </atlas>
    </sprite>
  </sprites>
</TextureLibrary>
)";

        constexpr StringView kSaveParams = R"({"document":"library:sprites"})";

    }  // namespace

    /// A real panel model over a library, a content root and document registries of the test's own: the shipped library is never read or written
    class SpriteLibraryDocumentTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _base = TestTempDirectory("sprite_lib_doc");
            MakeEmptyDirectory(_base);
            _root = _base / "root";
            _overlay = _base / "overlay";
            WriteFile(LibraryFile(), kLibraryText);
            MakeDirectory(_root / "assets");
        }

        void TearDown() override {
            _sourceHandle.Reset();
            _panelHandle.Reset();
            _model.Reset();
            RemoveDirectory(_base);
        }

        void Start(bool withOverlay = false) {
            _fileSystem.AddContentRoot(_root);
            if (withOverlay) {
                ASSERT_TRUE(_fileSystem.SetContentOverlay(_overlay));
            }
            _fileSystem.Initialize();
            _manager.Initialize();
            const auto deserializer = _manager.CreateDeserializer(kLibraryConfig);
            ASSERT_TRUE(deserializer);
            _library.Load(*deserializer);
            _model = New<SpriteLibraryPanelModel>();
            // What `TextureLibrary::Save` does, into the manager of the test
            _model->UseLibrary(&_library, [this](TextureLibrary& library) {
                ++_saves;
                return library.WriteInto(_manager.GetConfig(kLibraryConfig).GetPugiNode()) && _manager.SaveConfig(kLibraryConfig);
            });
            _model->UseConfigManager(&_manager);
            _model->Initialize();
            _sourceHandle = _documents.Add(_model->GetDocumentSource());
            _panelHandle = _panels.Add([this](Vector<EditorDocumentState>& out) { _model->AppendDocuments(out); });
            RegisterDocumentControl(_service, _documents, _panels, [] { return true; });
            RegisterSceneUndoControl(_service, [] { return nullptr; }, _history, {&_documents, &_panels, [] { return true; }});
        }

        ControlReply Call(StringView method, StringView params = {}) {
            return CallControlText(_service, 1, method, params);
        }

        /// `value` of `doc_get` as it stands in the answer, or the code of the refusal
        String Get(StringView path) {
            const ControlReply reply = Call("doc_get", Format(R"({{"document":"library:sprites","path":"{}"}})", path));
            return reply.IsOk() ? RawOf(reply.Result(), "value") : reply.ErrorCode();
        }

        /// A `doc_set` of the JSON value @p value
        ControlReply Set(StringView path, StringView value) {
            return Call("doc_set", Format(R"({{"document":"library:sprites","path":"{}","value":{}}})", path, value));
        }

        /// "ok", or the code of the refusal
        String SetCode(StringView path, StringView value) {
            const ControlReply reply = Set(path, value);
            return reply.IsOk() ? String("ok") : reply.ErrorCode();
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

        /// A call of the list or put methods on the library; `extra` is the JSON members after `path`, with the comma
        ControlReply Edit(StringView method, StringView extra) {
            return Call(method, Format(R"({{"document":"library:sprites","path":"sprites"{}}})", extra));
        }

        /// "ok" with the position and the size it answers, or the code of the refusal
        String InsertCode(StringView extra) {
            const ControlReply reply = Edit("doc_list_insert", extra);
            return reply.IsOk() ? Format("ok {} {}", IntOf(reply.Result(), "at").value_or(-1), IntOf(reply.Result(), "size").value_or(-1)) : String(reply.ErrorCode());
        }

        /// The names of the library in its order
        Vector<String> Names() const {
            Vector<String> names;
            for (const SpriteEntry& entry : _library.GetAll()) {
                names.push_back(String(entry.name.ToStringView()));
            }
            return names;
        }

        const SpriteEntry& Entry(PoolString name) const {
            const SpriteEntry* const entry = _library.GetSprite(name);
            EXPECT_NE(entry, nullptr);
            static const SpriteEntry kMissing;
            return entry != nullptr ? *entry : kMissing;
        }

        /// A drag over the preview of @p name, as the panel's slot notes it
        void DragInThePanel(PoolString name, const Rect& rect) {
            _model->SelectByName(name);
            _model->Update();
            _model->NoteDraggedRect(rect);
            _model->EndUpdate();
        }

        /// The panel's "Add" button
        bool AddInThePanel() {
            const PoolString command = EditorCommandIds::kSpriteLibraryAdd;
            return _model->RunCommand(command.ToStringView(), {});
        }

        SpriteLibraryDocument& Document() {
            return _model->GetDocument();
        }

        /// One step back or forward through the document's own `JumpTo`; `NothingToDo` at an end
        EditResult Undo() {
            const CommandHistory& steps = Document().GetSteps();
            return steps.CanUndo() ? Document().JumpTo(steps.GetPosition() - 1).value() : EditResult::NothingToDo;
        }

        EditResult Redo() {
            return Document().JumpTo(Document().GetSteps().GetPosition() + 1).value();
        }

        Path LibraryFile() const {
            return _root / "config" / "TextureLibrary.xml";
        }

        Path _base;
        Path _root;
        Path _overlay;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        TextureLibrary _library;
        IntrusivePtr<SpriteLibraryPanelModel> _model;
        ContentDocuments _documents;
        ContentDocumentsHandle _sourceHandle;
        EditorDocuments _panels;
        EditorDocumentsHandle _panelHandle;
        SceneEditHistory _history;
        ControlService _service;
        int _saves = 0;
    };

    TEST_F(SpriteLibraryDocumentTest, TheLibraryIsListedAndOpensByItsFileAlone) {
        ASSERT_NO_FATAL_FAILURE(Start());

        const ControlReply listed = Call("doc_list", R"({"kind":"library"})");
        Vector<String> rows;
        for (const JsonView item : MemberOf(listed.Result(), "documents").Items()) {
            rows.push_back(Format("{} {} {}", StringOf(item, "id"), StringOf(item, "path"), BoolOf(item, "open").value_or(false)));
        }
        EXPECT_EQ(rows, (Vector<String>{"library:sprites config/TextureLibrary.xml true"}));

        const ControlReply opened = Call("doc_open", R"({"path":"config/TextureLibrary.xml"})");
        ASSERT_TRUE(opened.IsOk()) << opened.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(opened.Result(), "id"), "library:sprites");
        EXPECT_EQ(Path(StringOf(opened.Result(), "file")), LibraryFile());
        EXPECT_EQ(Call("doc_open", R"({"path":"config/OtherLibrary.xml"})").ErrorCode(), "unknown_document");
        EXPECT_EQ(Call("doc_get", R"({"document":"library:other","path":"sprites[0].name"})").ErrorCode(), "unknown_document");
    }

    TEST_F(SpriteLibraryDocumentTest, APathNamesAPropertyOfAnEntryByItsPosition) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Get("sprites[0].name"), "\"queen\"");
        EXPECT_EQ(Get("sprites[1].srcRect.w"), "3.0");
        EXPECT_EQ(Get("sprites[1].atlas.source.texturePath"), "\"assets/rook.png\"");
        EXPECT_EQ(Get("sprites[0].atlas.name"), "\"\"") << "no atlas reads as the value that ends one";
        EXPECT_EQ(Get("sprites[0].atlas"), "not_found");
        EXPECT_EQ(Get("sprites[2].name"), "not_found");
        EXPECT_EQ(Get("sprites.name"), "not_found");
        EXPECT_EQ(Get("entries[0].name"), "not_found");
        EXPECT_EQ(Get("sprites[0].colour"), "not_found");
        EXPECT_EQ(Get("sprites"), "not_a_value");
        EXPECT_EQ(Get("sprites[0]"), "not_a_value");
        EXPECT_EQ(Get("sprites[0].srcRect"), "not_a_value");
        EXPECT_EQ(SetCode("sprites", "1"), "not_a_value");
        EXPECT_EQ(SetCode("sprites[0]", "1"), "not_a_value");
        EXPECT_EQ(SetCode("sprites[2].name", "\"x\""), "not_found");
        EXPECT_EQ(SetCode("sprites[0].name", "5"), "type_mismatch");
        EXPECT_EQ(SetCode("sprites[0].atlas.name", "5"), "type_mismatch");
        EXPECT_EQ(SetCode("sprites[0].srcRect.w", "\"wide\""), "type_mismatch");
        EXPECT_EQ(Call("doc_get", R"({"document":"library:sprites","path":"sprites[0].name","node":"Board"})").ErrorCode(), "invalid_params");
        EXPECT_TRUE(DirtyRows().empty());
    }

    TEST_F(SpriteLibraryDocumentTest, ASnapshotIsTheLibraryAsTheWriterGivesItOrAPartOfIt) {
        ASSERT_NO_FATAL_FAILURE(Start());
        const auto snapshot = [this](StringView path) { return Call("doc_snapshot", Format(R"({{"document":"library:sprites","path":"{}"}})", path)); };

        const ControlReply whole = Call("doc_snapshot", kSaveParams);
        ASSERT_TRUE(whole.IsOk()) << whole.ErrorMessage().c_str();
        const JsonView sprites = MemberOf(MemberOf(whole.Result(), "value"), "sprites");
        ASSERT_EQ(sprites.Size(), 2u);

        const ControlReply list = snapshot("sprites");
        EXPECT_EQ(RawOf(list.Result(), "value"), String(sprites.Raw()));
        const ControlReply entry = snapshot("sprites[1]");
        EXPECT_EQ(StringOf(MemberOf(entry.Result(), "value"), "name"), "rook");
        EXPECT_EQ(StringOf(MemberOf(MemberOf(entry.Result(), "value"), "atlas"), "name"), "pieces");
        const ControlReply rect = snapshot("sprites[1].srcRect");
        EXPECT_EQ(NumberOf(MemberOf(rect.Result(), "value"), "w"), 3.0);
        EXPECT_EQ(RawOf(snapshot("sprites[0].atlas.name").Result(), "value"), "\"\"");
        EXPECT_EQ(snapshot("sprites[2]").ErrorCode(), "not_found");
        EXPECT_EQ(snapshot("sprites[0].atlas").ErrorCode(), "not_found");
    }

    TEST_F(SpriteLibraryDocumentTest, ARenameKeepsThePlaceAndATakenOrAnEmptyNameChangesNothing) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(SetCode("sprites[0].name", "\"rook\""), "out_of_range");
        EXPECT_EQ(SetCode("sprites[0].name", "\"\""), "out_of_range");
        EXPECT_EQ(SetCode("sprites[0].name", "\"queen\""), "ok") << "the name held already";
        EXPECT_EQ(Entry(kQueen).srcRect.w, 8.0f);
        EXPECT_EQ(Document().GetSteps().GetStepCount(), 0u);
        EXPECT_TRUE(DirtyRows().empty());

        const ControlReply renamed = Set("sprites[0].name", "\"castle\"");

        ASSERT_TRUE(renamed.IsOk()) << renamed.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(renamed.Result(), "value"), "castle");
        EXPECT_EQ(Get("sprites[0].name"), "\"castle\"");
        EXPECT_EQ(Get("sprites[1].name"), "\"rook\"");
        EXPECT_EQ(_library.GetSprite(kQueen), nullptr);
        EXPECT_EQ(DirtyRows(), (Vector<String>{"library:sprites"}));

        ASSERT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(Get("sprites[0].name"), "\"queen\"");
    }

    TEST_F(SpriteLibraryDocumentTest, APackedSpriteTakesANameAndNothingThatPointsIntoItsAtlas) {
        ASSERT_NO_FATAL_FAILURE(Start());

        for (const StringView path : {"sprites[1].texturePath", "sprites[1].srcRect.x", "sprites[1].atlas.name", "sprites[1].atlas.source.texturePath"}) {
            const ControlReply refused = Set(path, "\"other\"");
            EXPECT_EQ(refused.ErrorCode(), "read_only") << String(path).c_str();
            EXPECT_NE(refused.ErrorMessage().find("unpack first"), String::npos) << refused.ErrorMessage().c_str();
        }
        // Of any sprite: Pack writes them
        EXPECT_EQ(SetCode("sprites[0].atlas.source.texturePath", "\"assets/queen.png\""), "read_only");
        EXPECT_EQ(SetCode("sprites[0].atlas.pack.padding", "2"), "read_only");
        EXPECT_TRUE(DirtyRows().empty());

        EXPECT_EQ(SetCode("sprites[1].name", "\"tower\""), "ok");
        EXPECT_EQ(Get("sprites[1].atlas.source.texturePath"), "\"assets/rook.png\"");
    }

    TEST_F(SpriteLibraryDocumentTest, AnAtlasNameMakesTheLinkAndAnEmptyOneRemovesIt) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(SetCode("sprites[0].atlas.name", "\"no spaces\""), "out_of_range");
        EXPECT_FALSE(Entry(kQueen).atlas.has_value());

        EXPECT_EQ(SetCode("sprites[0].atlas.name", "\"ui\""), "ok");
        ASSERT_TRUE(Entry(kQueen).atlas.has_value());
        EXPECT_EQ(Get("sprites[0].atlas.name"), "\"ui\"");

        const ControlReply cleared = Set("sprites[0].atlas.name", "\"\"");
        ASSERT_TRUE(cleared.IsOk()) << cleared.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(cleared.Result(), "value"), "");
        EXPECT_FALSE(Entry(kQueen).atlas.has_value());

        ASSERT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(Get("sprites[0].atlas.name"), "\"ui\"");
        ASSERT_EQ(Undo(), EditResult::Applied);
        EXPECT_FALSE(Entry(kQueen).atlas.has_value());
        EXPECT_TRUE(DirtyRows().empty());
    }

    TEST_F(SpriteLibraryDocumentTest, ASaveUnderAnOverlayChangesTheLineOfTheEditAndLeavesTheCheckoutAlone) {
        ASSERT_NO_FATAL_FAILURE(Start(/*withOverlay=*/true));
        ASSERT_EQ(SetCode("sprites[0].srcRect.w", "16"), "ok");
        EXPECT_EQ(ReadFile(LibraryFile()), kLibraryText) << "an edit stays in memory";

        const ControlReply saved = Call("doc_save", kSaveParams);

        const Path copy = _overlay / "config" / "TextureLibrary.xml";
        ASSERT_TRUE(saved.IsOk()) << saved.ErrorMessage().c_str();
        EXPECT_EQ(Path(StringOf(saved.Result(), "file")), copy);
        EXPECT_TRUE(DirtyRows().empty());
        EXPECT_EQ(ReadFile(LibraryFile()), kLibraryText);
        const Vector<String> changed = ChangedLines(kLibraryText, ReadFile(copy));
        ASSERT_EQ(changed.size(), 1u);
        EXPECT_NE(changed[0].find("w=\"16\""), String::npos) << changed[0].c_str();
    }

    TEST_F(SpriteLibraryDocumentTest, ASaveWithNothingToWriteDoesNotTouchTheFile) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_TRUE(Call("doc_save", kSaveParams).IsOk());

        EXPECT_EQ(_saves, 0);
    }

    TEST_F(SpriteLibraryDocumentTest, ASaveThatCannotWriteKeepsTheLibraryUnsaved) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(SetCode("sprites[0].srcRect.w", "16"), "ok");
        // A folder where the file was: nothing can be written there
        RemoveFileIfPresent(LibraryFile());
        MakeDirectory(LibraryFile());

        EXPECT_EQ(Call("doc_save", kSaveParams).ErrorCode(), "save_failed");
        EXPECT_EQ(DirtyRows(), (Vector<String>{"library:sprites"}));

        RemoveDirectory(LibraryFile());
        EXPECT_TRUE(Call("doc_save", kSaveParams).IsOk());
        EXPECT_TRUE(DirtyRows().empty());
        EXPECT_NE(ReadFile(LibraryFile()).find("w=\"16\""), String::npos);
    }

    TEST_F(SpriteLibraryDocumentTest, AnUndoBackToTheSavedLibraryIsCleanAndOneAwayFromItIsNot) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(SetCode("sprites[0].srcRect.w", "16"), "ok");
        ASSERT_EQ(SetCode("sprites[0].srcRect.w", "16"), "ok");
        EXPECT_EQ(Document().GetSteps().GetStepCount(), 1u) << "a value held already is no step";
        ASSERT_EQ(SetCode("sprites[0].srcRect.h", "12"), "ok");
        EXPECT_EQ(Document().GetSteps().GetStepCount(), 2u);

        ASSERT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(Get("sprites[0].srcRect.h"), "8.0");
        EXPECT_EQ(Get("sprites[0].srcRect.w"), "16.0") << "one write is one step";
        ASSERT_EQ(Undo(), EditResult::Applied);
        EXPECT_TRUE(DirtyRows().empty());
        ASSERT_EQ(Redo(), EditResult::Applied);
        EXPECT_EQ(DirtyRows(), (Vector<String>{"library:sprites"}));

        ASSERT_TRUE(Call("doc_save", kSaveParams).IsOk());
        EXPECT_TRUE(DirtyRows().empty());
        ASSERT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(DirtyRows(), (Vector<String>{"library:sprites"}));
        ASSERT_EQ(Redo(), EditResult::Applied);
        EXPECT_TRUE(DirtyRows().empty());
    }

    TEST_F(SpriteLibraryDocumentTest, JumpToMovesAlongTheStepsOfTheHistoryTheDocumentGives) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(SetCode("sprites[0].srcRect.w", "16"), "ok");
        ASSERT_EQ(SetCode("sprites[0].srcRect.h", "12"), "ok");
        ContentDocument& document = Document();
        const auto history = document.GetHistory();
        ASSERT_TRUE(history.has_value());
        ASSERT_NE(*history, nullptr);
        EXPECT_EQ((*history)->GetStepCount(), 2u);

        EXPECT_EQ(document.JumpTo(0).value(), EditResult::Applied);
        EXPECT_EQ(Get("sprites[0].srcRect.w"), "8.0");
        EXPECT_EQ(Get("sprites[0].srcRect.h"), "8.0");
        EXPECT_TRUE(DirtyRows().empty());

        EXPECT_EQ(document.JumpTo(2).value(), EditResult::Applied);
        EXPECT_EQ(Get("sprites[0].srcRect.h"), "12.0");
        EXPECT_EQ(DirtyRows(), (Vector<String>{"library:sprites"}));
        EXPECT_EQ(document.JumpTo(5).value(), EditResult::NothingToDo);
    }

    TEST_F(SpriteLibraryDocumentTest, ThePanelShowsAClientsWriteAndItsSaveMarksTheSavedPoint) {
        ASSERT_NO_FATAL_FAILURE(Start());
        _model->SelectByName(kQueen);
        _model->Update();

        ASSERT_EQ(SetCode("sprites[0].srcRect.w", "16"), "ok");
        _model->Update();

        EXPECT_EQ(_model->GetView().rectW, 16.0f);
        EXPECT_EQ(Entry(kQueen).srcRect.w, 16.0f) << "the stale field of the form is no edit of the panel";
        EXPECT_TRUE(_model->GetView().dirty);
        EXPECT_EQ(Document().GetSteps().GetStepCount(), 1u);

        EditorCommandEvent::Emit(EditorCommandIds::kTextureSave);
        _model->Update();

        EXPECT_FALSE(_model->GetView().dirty);
        EXPECT_NE(ReadFile(LibraryFile()).find("w=\"16\""), String::npos);
        ASSERT_EQ(Undo(), EditResult::Applied);
        _model->Update();
        EXPECT_TRUE(_model->GetView().dirty);
        EXPECT_EQ(_model->GetView().rectW, 8.0f);
    }

    TEST_F(SpriteLibraryDocumentTest, APanelEditDropsTheClientsStepsAndStaysUnsaved) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(SetCode("sprites[0].srcRect.w", "16"), "ok");

        ASSERT_TRUE(AddInThePanel());

        EXPECT_EQ(Undo(), EditResult::NothingToDo);
        EXPECT_EQ(DirtyRows(), (Vector<String>{"library:sprites"}));
        ASSERT_TRUE(Call("doc_save", kSaveParams).IsOk());
        EXPECT_TRUE(DirtyRows().empty());

        // An undo of a client's write does not take the panel's unsaved change with it
        ASSERT_TRUE(AddInThePanel());
        ASSERT_EQ(SetCode("sprites[0].srcRect.w", "20"), "ok");
        ASSERT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(DirtyRows(), (Vector<String>{"library:sprites"}));
    }

    TEST_F(SpriteLibraryDocumentTest, AClientsUndoTakesBackAPersonsDrag) {
        ASSERT_NO_FATAL_FAILURE(Start());
        DragInThePanel(kQueen, Rect(1, 1, 4, 4));
        ASSERT_EQ(DirtyRows(), (Vector<String>{"library:sprites"}));

        ASSERT_TRUE(Call("undo", kSaveParams).IsOk());

        EXPECT_EQ(Entry(kQueen).srcRect, Rect(0, 0, 8, 8));
        EXPECT_TRUE(DirtyRows().empty());
    }

    TEST_F(SpriteLibraryDocumentTest, ADragAfterAClientsWriteKeepsThatWritesStep) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(SetCode("sprites[0].srcRect.w", "16"), "ok");

        DragInThePanel(kQueen, Rect(1, 1, 4, 4));

        ASSERT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(Entry(kQueen).srcRect, Rect(0, 0, 16, 8));
        ASSERT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(Entry(kQueen).srcRect, Rect(0, 0, 8, 8));
        EXPECT_TRUE(DirtyRows().empty());
    }

    TEST_F(SpriteLibraryDocumentTest, AStepOverAnEntryChangedSinceIsDroppedAndOverwritesNothing) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(SetCode("sprites[0].srcRect.w", "16"), "ok");
        // As an accept of the Generate panel writes the library: past the panel and the history
        SpriteEntry changed = Entry(kQueen);
        changed.texturePath = "assets/queen_2.png"_intern;
        _library.AddOrUpdate(changed);

        EXPECT_EQ(Undo(), EditResult::StepDropped);

        EXPECT_EQ(Entry(kQueen).srcRect.w, 16.0f);
        EXPECT_EQ(Entry(kQueen).texturePath, changed.texturePath);
        EXPECT_EQ(Document().GetSteps().GetStepCount(), 0u);
        EXPECT_EQ(DirtyRows(), (Vector<String>{"library:sprites"}));
    }

    TEST_F(SpriteLibraryDocumentTest, AnUndoOfARenameIsDroppedWhenTheOldNameIsTakenSince) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(SetCode("sprites[0].name", "\"castle\""), "ok");
        SpriteEntry newcomer;
        newcomer.name = kQueen;
        _library.AddOrUpdate(newcomer);

        EXPECT_EQ(Undo(), EditResult::StepDropped);

        EXPECT_EQ(Get("sprites[0].name"), "\"castle\"");
        EXPECT_TRUE(Entry(kQueen).texturePath.Empty());
    }

    TEST_F(SpriteLibraryDocumentTest, TheUndoMethodTakesBackToTheSavedPointAndIsCleanThere) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(SetCode("sprites[0].srcRect.w", "16"), "ok");
        ASSERT_TRUE(Call("doc_save", kSaveParams).IsOk());
        ASSERT_EQ(SetCode("sprites[0].srcRect.h", "12"), "ok");
        ASSERT_EQ(DirtyRows(), (Vector<String>{"library:sprites"}));

        const ControlReply undone = Call("undo", kSaveParams);

        ASSERT_TRUE(undone.IsOk()) << undone.ErrorMessage().c_str();
        EXPECT_EQ(Get("sprites[0].srcRect.h"), "8.0");
        EXPECT_EQ(BoolOf(undone.Result(), "dirty"), Optional<bool>(false));
        EXPECT_TRUE(DirtyRows().empty());
        const ControlReply history = Call("history", kSaveParams);
        EXPECT_EQ(IntOf(history.Result(), "saved"), Optional<int64_t>(1));
        const ControlReply redone = Call("redo", kSaveParams);
        EXPECT_EQ(IntOf(redone.Result(), "applied"), Optional<int64_t>(1));
        EXPECT_EQ(DirtyRows(), (Vector<String>{"library:sprites"}));
    }

    TEST_F(SpriteLibraryDocumentTest, AfterAPanelEditTheHistoryIsEmpty) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(SetCode("sprites[0].srcRect.w", "16"), "ok");
        ASSERT_TRUE(AddInThePanel());

        const ControlReply history = Call("history", kSaveParams);
        const ControlReply undone = Call("undo", kSaveParams);

        EXPECT_EQ(IntOf(history.Result(), "count"), Optional<int64_t>(0));
        EXPECT_EQ(IntOf(undone.Result(), "applied"), Optional<int64_t>(0));
        EXPECT_EQ(Get("sprites[0].srcRect.w"), "16.0");
    }

    TEST_F(SpriteLibraryDocumentTest, AnInsertAddsASpriteAtTheEndOrAtAPositionAndUndoAndRedoBringItAndTakeItAway) {
        ASSERT_NO_FATAL_FAILURE(Start());
        constexpr StringView kBishop = R"(,"value":{"name":"bishop","texturePath":"assets/bishop.png","srcRect":{"x":1,"y":2,"w":3,"h":4}})";

        EXPECT_EQ(InsertCode(kBishop), "ok 2 3");
        EXPECT_EQ(InsertCode(R"(,"at":0,"value":{"name":"pawn","texturePath":"assets/pawn.png"})"), "ok 0 4");

        EXPECT_EQ(Names(), (Vector<String>{"pawn", "queen", "rook", "bishop"}));
        EXPECT_EQ(Get("sprites[3].srcRect.h"), "4.0");
        EXPECT_EQ(Document().GetSteps().GetStepCount(), 2u);
        EXPECT_EQ(DirtyRows(), (Vector<String>{"library:sprites"}));

        ASSERT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(Names(), (Vector<String>{"queen", "rook", "bishop"}));
        ASSERT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(Names(), (Vector<String>{"queen", "rook"}));
        EXPECT_TRUE(DirtyRows().empty());
        ASSERT_EQ(Redo(), EditResult::Applied);
        ASSERT_EQ(Redo(), EditResult::Applied);
        EXPECT_EQ(Names(), (Vector<String>{"pawn", "queen", "rook", "bishop"}));
        EXPECT_EQ(Get("sprites[3].srcRect.w"), "3.0");
    }

    TEST_F(SpriteLibraryDocumentTest, AnInsertOfATakenOrAnEmptyNameOrABadValueChangesNothing) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(InsertCode(R"(,"value":{"name":"queen"})"), "out_of_range");
        EXPECT_EQ(InsertCode(R"(,"value":{"name":""})"), "out_of_range");
        EXPECT_EQ(InsertCode(""), "out_of_range") << "a default sprite has no name";
        EXPECT_EQ(InsertCode(R"(,"at":3,"value":{"name":"pawn"})"), "out_of_range");
        EXPECT_EQ(InsertCode(R"(,"value":{"name":"pawn","colour":"red"})"), "invalid_params") << "an unknown key";
        EXPECT_EQ(InsertCode(R"(,"value":{"name":"pawn","srcRect":{"x":"wide"}})"), "invalid_params");
        EXPECT_EQ(InsertCode(R"(,"type":"Sprite","value":{"name":"pawn"})"), "invalid_params");
        EXPECT_EQ(InsertCode(R"(,"value":{"name":"pawn","atlas":{"name":"a","pack":{"padding":2}}})"), "read_only");
        EXPECT_EQ(InsertCode(R"(,"value":{"name":"pawn","atlas":{"name":"no way"}})"), "out_of_range");
        EXPECT_EQ(Call("doc_list_insert", R"({"document":"library:sprites","path":"sprites[0]","value":{"name":"pawn"}})").ErrorCode(), "not_a_list");

        EXPECT_EQ(Names(), (Vector<String>{"queen", "rook"}));
        EXPECT_EQ(Document().GetSteps().GetStepCount(), 0u);
        EXPECT_TRUE(DirtyRows().empty());
        EXPECT_EQ(InsertCode(R"(,"value":{"name":"pawn","atlas":{"name":"set"}})"), "ok 2 3");
        EXPECT_EQ(Get("sprites[2].atlas.name"), "\"set\"");
    }

    TEST_F(SpriteLibraryDocumentTest, AWriteAPutAndAnInsertRefuseAnotherSpritesNameInOtherLetters) {
        ASSERT_NO_FATAL_FAILURE(Start());

        const ControlReply set = Set("sprites[0].name", "\"Rook\"");
        EXPECT_EQ(set.ErrorCode(), "out_of_range");
        EXPECT_NE(String(set.ErrorMessage()).find("'rook'"), String::npos) << String(set.ErrorMessage()).c_str();
        EXPECT_EQ(Call("doc_put", R"({"document":"library:sprites","path":"sprites[0]","value":{"name":"Rook"}})").ErrorCode(), "out_of_range");
        EXPECT_EQ(InsertCode(R"(,"value":{"name":"Queen"})"), "out_of_range");

        EXPECT_EQ(Names(), (Vector<String>{"queen", "rook"}));
        EXPECT_EQ(Document().GetSteps().GetStepCount(), 0u);
        EXPECT_EQ(SetCode("sprites[0].name", "\"Queen\""), "ok") << "its own name in other letters";
    }

    TEST_F(SpriteLibraryDocumentTest, AWriteAPutAndAnInsertRefuseAGroupInOtherLetters) {
        ASSERT_NO_FATAL_FAILURE(Start());

        // `rook` is in the group `pieces`
        const ControlReply set = Set("sprites[0].atlas.name", "\"Pieces\"");
        EXPECT_EQ(set.ErrorCode(), "out_of_range");
        EXPECT_NE(String(set.ErrorMessage()).find("'pieces'"), String::npos) << String(set.ErrorMessage()).c_str();
        EXPECT_EQ(Call("doc_put", R"({"document":"library:sprites","path":"sprites[0]","value":{"name":"queen","atlas":{"name":"Pieces"}}})").ErrorCode(), "out_of_range");
        EXPECT_EQ(InsertCode(R"(,"value":{"name":"pawn","atlas":{"name":"Pieces"}})"), "out_of_range");

        EXPECT_EQ(Names(), (Vector<String>{"queen", "rook"}));
        EXPECT_FALSE(Entry(kQueen).atlas.has_value());
        EXPECT_EQ(Document().GetSteps().GetStepCount(), 0u);
    }

    TEST_F(SpriteLibraryDocumentTest, ALibraryThatHoldsBothSpellingsTakesWritesAndUndoesThem) {
        ASSERT_NO_FATAL_FAILURE(Start());
        SpriteEntry pair;
        pair.name = "QUEEN"_intern;
        _library.AddOrUpdate(pair);

        EXPECT_EQ(SetCode("sprites[0].srcRect.w", "16"), "ok");
        ASSERT_EQ(SetCode("sprites[2].name", "\"bishop\""), "ok");
        EXPECT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(Names(), (Vector<String>{"queen", "rook", "QUEEN"}));
    }

    TEST_F(SpriteLibraryDocumentTest, ARemoveTakesTheSpriteOutAndUndoPutsItBackAtItsPlaceWithItsAtlasLink) {
        ASSERT_NO_FATAL_FAILURE(Start());
        const String rookBefore = Get("sprites[1].atlas.source.texturePath");

        const ControlReply removed = Edit("doc_list_remove", R"(,"at":0)");

        ASSERT_TRUE(removed.IsOk()) << removed.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(removed.Result(), "size"), Optional<int64_t>(1));
        EXPECT_EQ(Names(), (Vector<String>{"rook"}));
        EXPECT_EQ(Edit("doc_list_remove", R"(,"at":1)").ErrorCode(), "out_of_range");
        EXPECT_EQ(Edit("doc_list_remove", "").ErrorCode(), "invalid_params") << "a remove requires at";
        EXPECT_EQ(Document().GetSteps().GetStepCount(), 1u);

        ASSERT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(Names(), (Vector<String>{"queen", "rook"}));
        EXPECT_EQ(Get("sprites[1].atlas.source.texturePath"), rookBefore);
        EXPECT_TRUE(DirtyRows().empty());
        ASSERT_EQ(Redo(), EditResult::Applied);
        EXPECT_EQ(Names(), (Vector<String>{"rook"}));
        EXPECT_EQ(DirtyRows(), (Vector<String>{"library:sprites"}));
    }

    TEST_F(SpriteLibraryDocumentTest, AStepOfAListEditIsDroppedWhenItsSpriteWasChangedOrItsNameTakenSince) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(InsertCode(R"(,"value":{"name":"pawn","texturePath":"assets/pawn.png"})"), "ok 2 3");
        SpriteEntry changed = Entry("pawn"_intern);
        changed.texturePath = "assets/pawn_2.png"_intern;
        _library.AddOrUpdate(changed);

        EXPECT_EQ(Undo(), EditResult::StepDropped) << "the sprite is not as the step left it";
        EXPECT_EQ(Names(), (Vector<String>{"queen", "rook", "pawn"}));

        ASSERT_EQ(Edit("doc_list_remove", R"(,"at":0)").IsOk(), true);
        SpriteEntry newcomer;
        newcomer.name = kQueen;
        _library.AddOrUpdate(newcomer);
        EXPECT_EQ(Undo(), EditResult::StepDropped) << "the name is another sprite's now";
        EXPECT_TRUE(Entry(kQueen).texturePath.Empty());
    }

    TEST_F(SpriteLibraryDocumentTest, APutReplacesASpriteOrItsRectInOneStepAndAnEqualValueIsNoStep) {
        ASSERT_NO_FATAL_FAILURE(Start());

        const ControlReply rect = Call("doc_put", R"({"document":"library:sprites","path":"sprites[0].srcRect","value":{"x":1,"y":2,"w":30,"h":40}})");
        ASSERT_TRUE(rect.IsOk()) << rect.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(rect.Result(), "changed"), Optional<bool>(true));
        EXPECT_EQ(BoolOf(rect.Result(), "dirty"), Optional<bool>(true));
        EXPECT_EQ(Get("sprites[0].srcRect.w"), "30.0");
        const ControlReply equal = Call("doc_put", R"({"document":"library:sprites","path":"sprites[0].srcRect","value":{"x":1,"y":2,"w":30,"h":40}})");
        EXPECT_EQ(BoolOf(equal.Result(), "changed"), Optional<bool>(false));
        EXPECT_EQ(Document().GetSteps().GetStepCount(), 1u);

        const ControlReply whole = Call("doc_put", R"({"document":"library:sprites","path":"sprites[0]","value":{"name":"castle","texturePath":"assets/castle.png"}})");
        ASSERT_TRUE(whole.IsOk()) << whole.ErrorMessage().c_str();
        EXPECT_EQ(Names(), (Vector<String>{"castle", "rook"}));
        EXPECT_EQ(Get("sprites[0].srcRect.w"), "0.0") << "what the value leaves out is the default";
        EXPECT_EQ(Document().GetSteps().GetStepCount(), 2u);

        ASSERT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(Get("sprites[0].name"), "\"queen\"");
        EXPECT_EQ(Get("sprites[0].srcRect.w"), "30.0");
        ASSERT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(Get("sprites[0].srcRect.w"), "8.0");
        EXPECT_TRUE(DirtyRows().empty());
        ASSERT_EQ(Redo(), EditResult::Applied);
        ASSERT_EQ(Redo(), EditResult::Applied);
        EXPECT_EQ(Names(), (Vector<String>{"castle", "rook"}));
    }

    TEST_F(SpriteLibraryDocumentTest, APutRefusedByTheRulesOfAWriteLeavesNoStepAndNothingChanged) {
        ASSERT_NO_FATAL_FAILURE(Start());
        const auto put = [this](StringView path, StringView value) { return Call("doc_put", Format(R"({{"document":"library:sprites","path":"{}","value":{}}})", path, value)).ErrorCode(); };

        EXPECT_EQ(put("sprites[1].srcRect", R"({"x":0,"y":0,"w":9,"h":9})"), "read_only") << "a packed sprite's rect points into its atlas";
        EXPECT_EQ(put("sprites[1]", R"({"name":"rook","texturePath":"assets/other.png"})"), "read_only");
        EXPECT_EQ(put("sprites[0]", R"({"name":"queen","atlas":{"name":"a","source":{"texturePath":"x"}}})"), "read_only");
        EXPECT_EQ(put("sprites[0]", R"({"name":"rook"})"), "out_of_range") << "a taken name";
        EXPECT_EQ(put("sprites[0]", R"({"name":""})"), "out_of_range");
        EXPECT_EQ(put("sprites[0]", R"({"name":"queen","extra":1})"), "invalid_params");
        EXPECT_EQ(put("sprites[0].srcRect", R"({"x":"a"})"), "invalid_params");
        EXPECT_EQ(put("sprites[0].srcRect", "[1]"), "invalid_params");
        EXPECT_EQ(put("sprites[0].name", R"({"a":1})"), "type_mismatch");
        EXPECT_EQ(put("sprites", "[]"), "not_editable");
        EXPECT_EQ(put("sprites[5]", "{}"), "not_found");

        EXPECT_EQ(Document().GetSteps().GetStepCount(), 0u);
        EXPECT_TRUE(DirtyRows().empty());
        EXPECT_EQ(Get("sprites[0].srcRect.w"), "8.0");
    }

    TEST_F(SpriteLibraryDocumentTest, APackedSpriteTakesAPutOfItsWholeValueWithANewName) {
        ASSERT_NO_FATAL_FAILURE(Start());

        const ControlReply reply = Call("doc_put", R"({"document":"library:sprites","path":"sprites[1]","value":{"name":"tower","texturePath":"assets/atlases/pieces.png",)"
                                                   R"("srcRect":{"x":1,"y":2,"w":3,"h":4},"atlas":{"name":"pieces","source":{"texturePath":"assets/rook.png",)"
                                                   R"("rect":{"x":0,"y":0,"w":3,"h":4}}}}})");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(Names(), (Vector<String>{"queen", "tower"}));
        EXPECT_EQ(Get("sprites[1].atlas.source.texturePath"), "\"assets/rook.png\"");
    }

    TEST_F(SpriteLibraryDocumentTest, APutOfAScalarIsAWriteOfThatLeaf) {
        ASSERT_NO_FATAL_FAILURE(Start());

        const ControlReply reply = Call("doc_put", R"({"document":"library:sprites","path":"sprites[0].srcRect.w","value":16})");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(reply.Result(), "changed"), Optional<bool>(true));
        EXPECT_EQ(Entry(kQueen).srcRect.w, 16.0f);
        EXPECT_EQ(Call("doc_put", R"({"document":"library:sprites","path":"sprites[1].srcRect.w","value":16})").ErrorCode(), "read_only");
    }

    TEST_F(SpriteLibraryDocumentTest, AnAddedSpriteIsSavedIntoTheFileAtItsPlaceInTheList) {
        ASSERT_NO_FATAL_FAILURE(Start(/*withOverlay=*/true));
        ASSERT_EQ(InsertCode(R"(,"at":1,"value":{"name":"bishop","texturePath":"assets/bishop.png","srcRect":{"x":0,"y":0,"w":5,"h":6}})"), "ok 1 3");

        const ControlReply saved = Call("doc_save", kSaveParams);

        ASSERT_TRUE(saved.IsOk()) << saved.ErrorMessage().c_str();
        const String text = ReadFile(_overlay / "config" / "TextureLibrary.xml");
        const size_t queen = text.find("name=\"queen\"");
        const size_t bishop = text.find("name=\"bishop\"");
        const size_t rook = text.find("name=\"rook\"");
        ASSERT_NE(bishop, String::npos) << text.c_str();
        EXPECT_TRUE(queen < bishop && bishop < rook) << "the order of the list is the order of the file";
        EXPECT_NE(text.find("<!-- The pieces -->"), String::npos);
        EXPECT_TRUE(DirtyRows().empty());
        ASSERT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(DirtyRows(), (Vector<String>{"library:sprites"})) << "the saved file holds the sprite";
    }

    TEST_F(SpriteLibraryDocumentTest, ThePanelsSelectionStaysOnItsSpriteThroughAnInsertAndARemoveBeforeIt) {
        ASSERT_NO_FATAL_FAILURE(Start());
        _model->SelectByName("rook"_intern);
        _model->Update();
        ASSERT_EQ(_model->GetSelectedIndex(), 1);

        ASSERT_EQ(InsertCode(R"(,"at":0,"value":{"name":"pawn"})"), "ok 0 3");
        EXPECT_EQ(_model->GetSelectedIndex(), 2);
        ASSERT_EQ(InsertCode(R"(,"value":{"name":"bishop"})"), "ok 3 4");
        EXPECT_EQ(_model->GetSelectedIndex(), 2) << "an insert after it moves nothing";
        ASSERT_TRUE(Edit("doc_list_remove", R"(,"at":1)").IsOk());
        EXPECT_EQ(_model->GetSelectedIndex(), 1);
        ASSERT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(_model->GetSelectedIndex(), 2);
        ASSERT_TRUE(Edit("doc_list_remove", R"(,"at":2)").IsOk());
        _model->Update();
        ASSERT_NE(_model->GetSelected(), nullptr);
        EXPECT_EQ(_model->GetSelected()->name, "bishop"_intern) << "the selected sprite left: the one that took its place";
    }

}  // namespace BECore::Tests
