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

        const SpriteEntry& Entry(PoolString name) const {
            const SpriteEntry* const entry = _library.GetSprite(name);
            EXPECT_NE(entry, nullptr);
            static const SpriteEntry kMissing;
            return entry != nullptr ? *entry : kMissing;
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

}  // namespace BECore::Tests
