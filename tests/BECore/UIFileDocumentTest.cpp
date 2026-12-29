// A `.ui.xml` screen as a document: read, written by property path, undone and saved with no scene and no control service, over a content root of
// the test's own.

#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/UI/UIDocument.h>
#include <BECore/UI/UIDocumentLoader.h>
#include <BECore/UI/UIFileDocument.h>
#include <BECore/UI/UIScreenContent.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // Written by hand: comments, its own attribute order, an explicit default, an attribute no field reads, an element and a component that do not load
        constexpr const char* kScreen = R"(<?xml version="1.0" encoding="UTF-8"?>
<!--
  The screen the tests edit.
-->
<ui>
  <elements>
    <!-- the head-up display -->
    <element type="UIElement" name="Hud" y="16" x="16" width="240" height="120" color="@primary" opacity="1" mood="calm">
      <children>
        <element type="UIElement" name="Off" enabled="false" x="99" />
        <!-- the score, top left -->
        <element type="UIElement" name="Score" x="12" y="10" width="216" height="32">
          <components>
            <component type="UITextComponent" text="Score" wrap="false" />
            <component type="UITextComponent" text="Ignored" />
          </components>
        </element>
      </children>
    </element>
  </elements>
  <variants>
    <variant when="orientation:portrait">
      <overrides>
        <set element="Hud" anchor="Top" x="0" width="90%" />
      </overrides>
    </variant>
  </variants>
</ui>
)";

        constexpr StringView kScreenPath = "assets/ui/hud.ui.xml";
        constexpr StringView kHudX = "elements[0].style.x.value";
        constexpr StringView kScoreText = "elements[0].children[0].components[0].text";

        PropertyValue Number(int64_t value) {
            return PropertyValue(std::in_place_type<int64_t>, value);
        }

        PropertyValue Text(StringView value) {
            return PropertyValue(std::in_place_type<String>, String(value));
        }

        ContentAddress At(StringView path) {
            ContentAddress address;
            address.path = String(path);
            return address;
        }

        /// @p text with the one occurrence of @p from replaced by @p to
        String Replaced(String text, StringView from, StringView to) {
            const size_t found = text.find(from.data(), 0, from.size());
            if (found == String::npos) {
                ADD_FAILURE() << "no '" << String(from).c_str() << "' in the text";
                return text;
            }
            text.replace(found, from.size(), to.data(), to.size());
            return text;
        }

    }  // namespace

    class UIFileDocumentTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _folder = TestTempDirectory("BagiEngineUIFileDocumentTest");
            RemoveDirectory(_folder);
            WriteFile(File(), kScreen);
            _fileSystem.AddContentRoot(_folder / "root");
            // The loader of a screen reads through the program's FileSystem, where this root has to be content too
            _mount.emplace(_folder / "root");
        }

        void TearDown() override {
            _mount.reset();
            RemoveDirectory(_folder);
        }

        Path File() const {
            return _folder / "root" / "assets" / "ui" / "hud.ui.xml";
        }

        Path OverlayFile() const {
            return _folder / "overlay" / "assets" / "ui" / "hud.ui.xml";
        }

        /// The document, with the content overlay when @p overlay. Use through ASSERT_NO_FATAL_FAILURE
        void Start(bool overlay = false) {
            if (overlay) {
                ASSERT_TRUE(_fileSystem.SetContentOverlay(_folder / "overlay"));
            }
            _fileSystem.Initialize();
            _document = MakeUnique<UIFileDocument>(_fileSystem, PoolString::Intern(kScreenPath));
        }

        /// The value as JSON, or the code of the refusal
        String Read(const ContentAddress& address) {
            const std::expected<PropertyValue, ControlError> value = _document->Get(address);
            if (!value) {
                return String(value.error().code);
            }
            String text;
            JsonWriter writer(text);
            WritePropertyValue(writer, *value);
            return text;
        }

        String Read(StringView path) {
            return Read(At(path));
        }

        /// Empty, or the code of the refusal
        String Write(StringView path, const PropertyValue& value) {
            const std::expected<void, ControlError> written = _document->Set(At(path), value);
            return written ? String() : String(written.error().code);
        }

        /// The snapshot, or the code of the refusal
        String Snapshot(StringView path = {}) {
            String text;
            JsonWriter writer(text);
            const std::expected<void, ControlError> written = _document->WriteSnapshot(At(path), writer);
            return written ? text : String(written.error().code);
        }

        /// The notes of a save that has to succeed
        Vector<String> Save() {
            std::expected<Vector<String>, ControlError> saved = _document->Save();
            if (!saved) {
                ADD_FAILURE() << saved.error().message.c_str();
                return {};
            }
            return std::move(*saved);
        }

        /// `changed` or `same` for a put that was taken, or the code of the refusal
        String Put(StringView path, StringView json) {
            JsonTape tape;
            EXPECT_TRUE(tape.Parse(json).has_value()) << String(json).c_str();
            const std::expected<bool, ControlError> changed = _document->Put(At(path), JsonView(tape, 0));
            return changed ? String(*changed ? "changed" : "same") : String(changed.error().code);
        }

        /// `<at> of <size>` of an insert that was taken, or the code of the refusal; @p json is the `value` when it is not empty
        String Insert(StringView path, Optional<size_t> at, StringView type = {}, StringView json = {}) {
            JsonTape tape;
            Optional<JsonView> element;
            if (!json.empty()) {
                EXPECT_TRUE(tape.Parse(json).has_value()) << String(json).c_str();
                element = JsonView(tape, 0);
            }
            const std::expected<ListEditResult, ControlError> inserted = _document->ListInsert(At(path), at, type, element);
            return inserted ? Format("{} of {}", inserted->at, inserted->size) : String(inserted.error().code);
        }

        String Remove(StringView path, size_t at) {
            const std::expected<ListEditResult, ControlError> removed = _document->ListRemove(At(path), at);
            return removed ? Format("{} of {}", removed->at, removed->size) : String(removed.error().code);
        }

        Optional<EditResult> Undo() {
            const auto result = _document->Undo();
            return result ? Optional<EditResult>(*result) : Optional<EditResult>();
        }

        Optional<EditResult> Redo() {
            const auto result = _document->Redo();
            return result ? Optional<EditResult>(*result) : Optional<EditResult>();
        }

        Path _folder;
        FileSystem _fileSystem;
        UniquePtr<UIFileDocument> _document;
        Optional<ScopedContentMount> _mount;
    };

    TEST_F(UIFileDocumentTest, TheScreenIsReadByPropertyPathAsItLoads) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Read(kHudX), "16.0");
        // The element that is switched off does not load, so it has no index
        EXPECT_EQ(Read("elements[0].children[0].name"), "\"Score\"");
        EXPECT_EQ(Read(kScoreText), "\"Score\"");
        EXPECT_EQ(Read("elements[0].children[0].components[1].text"), "not_found");
        EXPECT_EQ(Read("elements[1].name"), "not_found");
        EXPECT_EQ(Read("elements[0]"), "not_a_value");
        EXPECT_EQ(Read("elements[0].style.minWidth.value"), "not_found");
        ContentAddress withNode = At(kHudX);
        withNode.node = SceneNodeRef{String("Hud"), 0};
        EXPECT_EQ(Read(withNode), "invalid_params");

        const String whole = Snapshot();
        EXPECT_NE(whole.find(R"("elements":[)"), String::npos) << whole.c_str();
        EXPECT_NE(whole.find(R"("variants":[)"), String::npos) << whole.c_str();
        const String text = Snapshot("elements[0].children[0].components[0]");
        EXPECT_NE(text.find(R"("text":"Score")"), String::npos) << text.c_str();
        EXPECT_EQ(Snapshot("elements[0].children[0].name"), "\"Score\"");
        EXPECT_EQ(Snapshot("elements[3]"), "not_found");

        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_TRUE(Save().empty());
        EXPECT_EQ(ReadFile(File()), kScreen);
    }

    TEST_F(UIFileDocumentTest, ARefusedWriteChangesNothing) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Write(kHudX, Text("wide")), "type_mismatch");
        EXPECT_EQ(Write("elements[0].style.minWidth.value", Number(4)), "not_found");
        EXPECT_EQ(Write("elements[0]", Number(4)), "not_a_value");
        EXPECT_EQ(Write("elements[0].layout", Text("Spiral")), "out_of_range");

        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_EQ(Undo(), EditResult::NothingToDo);
    }

    TEST_F(UIFileDocumentTest, AChannelOfAThemeTokenColourTakesNoWrite) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Write("elements[0].color.r", Number(10)), "read_only");
        EXPECT_EQ(Write("elements[0].color.a", Number(0)), "read_only");

        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_EQ(Read("elements[0].color.r"), "0");
        // A literal colour takes it
        EXPECT_EQ(Write("elements[0].children[0].color.r", Number(10)), "");
        ASSERT_EQ(Save().size(), 0u);
        EXPECT_NE(ReadFile(File()).find(R"(color="@primary")"), String::npos);
    }

    TEST_F(UIFileDocumentTest, ASaveChangesTheLineOfTheEditedFieldAlone) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_EQ(Write(kHudX, Number(40)), "");
        EXPECT_TRUE(_document->GetInfo().dirty);
        EXPECT_EQ(ReadFile(File()), kScreen);
        EXPECT_TRUE(Save().empty());

        // The comments, the order, the token, the explicit default and the unknown attribute are all of the file's own
        EXPECT_EQ(ChangedLines(kScreen, ReadFile(File())),
                  (Vector<String>{R"(    <element type="UIElement" name="Hud" y="16" x="40" width="240" height="120" color="@primary" opacity="1" mood="calm">)"}));
        EXPECT_FALSE(_document->GetInfo().dirty);
    }

    TEST_F(UIFileDocumentTest, AStyleValueBackAtItsDefaultLeavesTheElement) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_EQ(Write(kHudX, Number(0)), "");
        EXPECT_TRUE(Save().empty());

        EXPECT_EQ(ChangedLines(kScreen, ReadFile(File())), (Vector<String>{R"(    <element type="UIElement" name="Hud" y="16" width="240" height="120" color="@primary" opacity="1" mood="calm">)"}));
    }

    TEST_F(UIFileDocumentTest, MarginAndPaddingAreEditedByPathAndSavedAsOneAttributeEach) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_EQ(Write("elements[0].style.margin.left", Number(5)), "");
        ASSERT_EQ(Write("elements[0].style.padding.top", Number(7)), "");
        EXPECT_EQ(Read("elements[0].style.margin.left"), "5.0");
        EXPECT_TRUE(Save().empty());

        EXPECT_EQ(ChangedLines(kScreen, ReadFile(File())),
                  (Vector<String>{R"(    <element type="UIElement" name="Hud" y="16" x="16" width="240" height="120" color="@primary" opacity="1" mood="calm" margin="5,0,0,0" padding="0,7,0,0">)"}));
    }

    TEST_F(UIFileDocumentTest, ANestedChildAndAComponentAreSavedAndWhatDoesNotLoadStays) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_EQ(Write("elements[0].children[0].style.y.value", Number(11)), "");
        ASSERT_EQ(Write(kScoreText, Text("Points")), "");
        EXPECT_TRUE(Save().empty());

        // The element that is switched off and the second text component are where they were, as are the variants
        String expected = Replaced(kScreen, R"(y="10")", R"(y="11")");
        expected = Replaced(std::move(expected), R"(text="Score")", R"(text="Points")");
        EXPECT_EQ(ReadFile(File()), expected);

        // What the file loads as is what the document holds
        const auto resource = UIDocumentLoader().LoadSync(PoolString::Intern(File().View()));
        auto* const screen = static_cast<UIDocument*>(resource.Get());
        UIScreenContent loaded;
        ASSERT_TRUE(screen->Instantiate(loaded));
        String text;
        JsonWriter writer(text);
        JsonStreamSerializer serializer(writer);
        loaded.Serialize(serializer);
        serializer.Finish();
        EXPECT_EQ(text, Snapshot());
    }

    TEST_F(UIFileDocumentTest, AWriteIsOneStepAndAnUndoAfterASaveIsUnsavedAgain) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_EQ(Write(kHudX, Number(16)), "");  // the value it holds
        EXPECT_EQ(Undo(), EditResult::NothingToDo);

        ASSERT_EQ(Write(kHudX, Number(40)), "");
        ASSERT_EQ(Write(kScoreText, Text("Points")), "");
        EXPECT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(Read(kScoreText), "\"Score\"");
        EXPECT_EQ(Read(kHudX), "40.0");
        EXPECT_TRUE(Save().empty());

        EXPECT_EQ(Undo(), EditResult::Applied);
        EXPECT_TRUE(_document->HasUnsavedEdits());
        EXPECT_EQ(Redo(), EditResult::Applied);
        EXPECT_FALSE(_document->HasUnsavedEdits());

        EXPECT_EQ(Undo(), EditResult::Applied);
        EXPECT_TRUE(Save().empty());
        EXPECT_EQ(ReadFile(File()), kScreen);
    }

    TEST_F(UIFileDocumentTest, WithAContentOverlayTheCopyTakesTheSaveAndTheCheckoutStays) {
        ASSERT_NO_FATAL_FAILURE(Start(/*overlay=*/true));

        ASSERT_EQ(Write(kHudX, Number(40)), "");
        EXPECT_EQ(_document->GetInfo().file, String(OverlayFile().View()));
        EXPECT_TRUE(Save().empty());

        EXPECT_EQ(ReadFile(File()), kScreen);
        EXPECT_EQ(ChangedLines(kScreen, ReadFile(OverlayFile())).size(), 1u);
    }

    TEST_F(UIFileDocumentTest, AChangedFileWinsOverUnsavedEditsAndTheNextSaveSaysSo) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Write(kHudX, Number(40)), "");
        const String theirs = Replaced(kScreen, R"(height="120")", R"(height="130")");
        WriteFile(File(), theirs);

        EXPECT_EQ(Read(kHudX), "16.0");
        EXPECT_EQ(Read("elements[0].style.height.value"), "130.0");
        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_EQ(Undo(), EditResult::NothingToDo);

        const Vector<String> notes = Save();
        ASSERT_EQ(notes.size(), 1u);
        EXPECT_NE(notes.front().find("dropped"), String::npos) << notes.front().c_str();
        EXPECT_EQ(ReadFile(File()), theirs);
        EXPECT_TRUE(Save().empty());
    }

    TEST_F(UIFileDocumentTest, ASaveThatFindsTheFileChangedWritesNothingAndSaysSo) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Write(kHudX, Number(40)), "");
        const String theirs = Replaced(kScreen, R"(height="120")", R"(height="130")");
        WriteFile(File(), theirs);

        EXPECT_EQ(Save().size(), 1u);

        EXPECT_EQ(ReadFile(File()), theirs);
    }

    TEST_F(UIFileDocumentTest, AFileThatIsGoneOrDoesNotLoadCleanlyRefusesWithTheLine) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Write(kHudX, Number(40)), "");

        const struct {
            String text;
            StringView reason;
        } cases[] = {
            {String("<ui>\n  <elements>\n</ui>\n"), "does not parse: line 3"},
            {Replaced(kScreen, R"(type="UIElement" name="Score")", R"(type="UIWheel" name="Score")"), "line 12: Unknown factory type: 'UIWheel'"},
            {Replaced(kScreen, R"(width="216")", R"(width="wide")"), "line 12: Invalid value: 'wide'"},
        };
        for (const auto& bad : cases) {
            WriteFile(File(), bad.text);
            const auto saved = _document->Save();
            ASSERT_FALSE(saved.has_value()) << bad.text.c_str();
            EXPECT_EQ(saved.error().code, "not_editable");
            EXPECT_NE(saved.error().message.find(bad.reason.data(), 0, bad.reason.size()), String::npos) << saved.error().message.c_str();
            EXPECT_EQ(Read(kHudX), "not_editable");
            EXPECT_EQ(ReadFile(File()), bad.text);
        }
        RemoveFileIfPresent(File());
        EXPECT_EQ(Read(kHudX), "not_editable");
        EXPECT_FALSE(PathExists(File()));

        WriteFile(File(), kScreen);
        EXPECT_EQ(Read(kHudX), "40.0");
        EXPECT_TRUE(_document->HasUnsavedEdits());
    }

    TEST_F(UIFileDocumentTest, TheHistoryIsMovedAlongByJumpToAndRowDirtyFollows) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ContentDocument& document = *_document;
        ASSERT_EQ(Write(kHudX, Number(40)), "");
        ASSERT_EQ(Write(kScoreText, Text("Points")), "");

        const auto history = document.GetHistory();
        ASSERT_TRUE(history.has_value());
        ASSERT_NE(*history, nullptr);
        EXPECT_EQ((*history)->GetStepCount(), 2u);

        EXPECT_EQ(document.JumpTo(0).value(), EditResult::Applied);
        EXPECT_EQ(Read(kHudX), "16.0");
        EXPECT_EQ(Read(kScoreText), "\"Score\"");
        EXPECT_FALSE(document.GetInfo().dirty);

        EXPECT_EQ(document.JumpTo(2).value(), EditResult::Applied);
        EXPECT_EQ(Read(kHudX), "40.0");
        EXPECT_EQ(Read(kScoreText), "\"Points\"");
        EXPECT_TRUE(document.GetInfo().dirty);
    }

    TEST_F(UIFileDocumentTest, AChangedFileLeavesNoStepsToJumpToAndAGoneFileRefusesTheHistory) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ContentDocument& document = *_document;
        ASSERT_EQ(Write(kHudX, Number(40)), "");
        EXPECT_TRUE(Save().empty());

        WriteFile(File(), Replaced(ReadFile(File()), R"(height="120")", R"(height="121")"));
        const auto history = document.GetHistory();
        ASSERT_TRUE(history.has_value());
        EXPECT_EQ((*history)->GetStepCount(), 0u);
        EXPECT_EQ(document.JumpTo(0).value(), EditResult::NothingToDo);

        RemoveFileIfPresent(File());
        const auto gone = document.GetHistory();
        ASSERT_FALSE(gone.has_value());
        EXPECT_EQ(gone.error().code, "not_editable");
    }

    TEST_F(UIFileDocumentTest, AFileThatCannotBeWrittenStaysUnsaved) {
        ASSERT_NO_FATAL_FAILURE(Start(/*overlay=*/true));
        ASSERT_EQ(Write(kHudX, Number(40)), "");
        WriteFile(OverlayFile().Parent(), "");  // a file where the save needs a folder

        const auto saved = _document->Save();

        ASSERT_FALSE(saved.has_value());
        EXPECT_EQ(saved.error().code, "save_failed");
        EXPECT_TRUE(_document->HasUnsavedEdits());
        EXPECT_EQ(ReadFile(File()), kScreen);
    }

    TEST_F(UIFileDocumentTest, APutReplacesAListAnElementAndALeafAsOneStepEach) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_EQ(Put("elements[0].children", R"([{"type":"UIElement","name":"Lives","x":"1"}])"), "changed");
        EXPECT_EQ(Read("elements[0].children[0].name"), "\"Lives\"");
        EXPECT_EQ(Read("elements[0].children[1].name"), "not_found");
        ASSERT_EQ(Put("elements[0].children[0]", R"({"type":"UIElement","name":"Coins"})"), "changed");
        EXPECT_EQ(Read("elements[0].children[0].name"), "\"Coins\"");
        ASSERT_EQ(Put("elements[0].name", "\"Main\""), "changed");
        EXPECT_EQ(Read("elements[0].name"), "\"Main\"");

        EXPECT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(Read("elements[0].name"), "\"Hud\"");
        EXPECT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(Read("elements[0].children[0].name"), "\"Lives\"");
        EXPECT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(Read("elements[0].children[0].name"), "\"Score\"");
        EXPECT_EQ(Undo(), EditResult::NothingToDo);
        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_EQ(Redo(), EditResult::Applied);
        EXPECT_EQ(Read("elements[0].children[0].name"), "\"Lives\"");
    }

    TEST_F(UIFileDocumentTest, APutOfWhatTheScreenHoldsIsNoStep) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Put("elements[0]", Snapshot("elements[0]")), "same");
        EXPECT_EQ(Put("elements[0].children", Snapshot("elements[0].children")), "same");
        EXPECT_EQ(Put("elements[0].name", "\"Hud\""), "same");

        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_EQ(Undo(), EditResult::NothingToDo);
    }

    TEST_F(UIFileDocumentTest, ARefusedPutChangesNothingAndLeavesNoStep) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Put("variants", "[]"), "not_editable");
        EXPECT_EQ(Put("variants[0].when", "\"x\""), "not_editable");
        EXPECT_EQ(Put("elements[0].children", R"([{"type":"UIElement","bogus":1}])"), "invalid_params");
        EXPECT_EQ(Put("elements[0].children", R"([{"type":"UIWheel"}])"), "invalid_params");
        EXPECT_EQ(Put("elements[0].children", R"({"name":"x"})"), "invalid_params");
        EXPECT_EQ(Put("elements[7]", "{}"), "out_of_range");
        EXPECT_EQ(Put("elements[0].nothing.deeper", "{}"), "not_found");

        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_EQ(Undo(), EditResult::NothingToDo);
        EXPECT_EQ(Read(kScoreText), "\"Score\"");
    }

    TEST_F(UIFileDocumentTest, AnElementIsInsertedWithATypeOrAValueAndTakenOut) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Insert("elements", {}, "UIElement"), "1 of 2");
        EXPECT_EQ(Insert("elements", 0, "UIElement", R"({"name":"First"})"), "0 of 3");
        EXPECT_EQ(Insert("elements[2].children", {}, {}, R"({"type":"UIElement","name":"Inner","x":"3"})"), "0 of 1");
        EXPECT_EQ(Read("elements[0].name"), "\"First\"");
        EXPECT_EQ(Read("elements[2].children[0].name"), "\"Inner\"");
        EXPECT_EQ(Insert("elements[2].children[0].components", {}, "UITextComponent"), "0 of 1");

        EXPECT_EQ(Remove("elements", 0), "0 of 2");
        EXPECT_EQ(Remove("elements[1].children", 0), "0 of 0");
        EXPECT_EQ(Read("elements[0].name"), "\"Hud\"");
        for (int step = 0; step < 6; ++step) {
            EXPECT_EQ(Undo(), EditResult::Applied) << step;
        }
        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_EQ(Read("elements[1].name"), "not_found");
        EXPECT_EQ(Redo(), EditResult::Applied);
        EXPECT_EQ(Read("elements[1].name"), "\"\"");
    }

    TEST_F(UIFileDocumentTest, ARefusedListEditChangesNothing) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Insert("variants", {}), "not_editable");
        EXPECT_EQ(Remove("variants", 0), "not_editable");
        EXPECT_EQ(Insert("elements[0].name", {}), "not_a_list");
        EXPECT_EQ(Insert("elements", 5, "UIElement"), "out_of_range");
        EXPECT_EQ(Insert("elements", {}, "UIWheel"), "unknown_type");
        EXPECT_EQ(Insert("elements", {}), "type_mismatch");
        EXPECT_EQ(Insert("elements", {}, "UIElement", R"({"type":"UIStack"})"), "invalid_params");
        EXPECT_EQ(Insert("elements", {}, {}, R"({"type":"UIElement","bogus":1})"), "invalid_params");
        EXPECT_EQ(Remove("elements", 4), "out_of_range");
        EXPECT_EQ(Remove("elements[0].name", 0), "not_a_list");

        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_EQ(Undo(), EditResult::NothingToDo);
    }

    TEST_F(UIFileDocumentTest, ASecondComponentOfAClassIsRefusedAndNoStepIsLeft) {
        ASSERT_NO_FATAL_FAILURE(Start());
        const String before = Snapshot();

        EXPECT_EQ(Insert("elements[0].children[0].components", {}, "UITextComponent"), "component_exists");
        EXPECT_EQ(Insert("elements[0].children[0].components", 0, {}, R"({"type":"UITextComponent","text":"Again"})"), "component_exists");
        const char* const twoOfAClass = R"([{"type":"UITextComponent","text":"A"},{"type":"UITextComponent","text":"B"}])";
        EXPECT_EQ(Put("elements[0].children[0].components", twoOfAClass), "invalid_params");
        EXPECT_EQ(Put("elements[0].children[0]", Format(R"({{"type":"UIElement","name":"Score","components":{}}})", twoOfAClass)), "invalid_params");

        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_EQ(Undo(), EditResult::NothingToDo);
        EXPECT_EQ(Snapshot(), before);
    }

    TEST_F(UIFileDocumentTest, ASaveWritesAnAddedElementAndKeepsTheCommentsAndWhatDoesNotLoad) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_EQ(Insert("elements[0].children", 0, {}, R"({"type":"UIElement","name":"Lives","x":"1"})"), "0 of 2");
        ASSERT_EQ(Insert("elements", {}, "UIElement", R"({"name":"Footer"})"), "1 of 2");
        ASSERT_EQ(Insert("elements", 1, "UIElement", R"({"name":"Gone"})"), "1 of 3");
        ASSERT_EQ(Remove("elements", 1), "1 of 2");
        EXPECT_TRUE(Save().empty());

        const String saved = ReadFile(File());
        EXPECT_NE(saved.find("<!-- the head-up display -->"), String::npos);
        EXPECT_NE(saved.find(R"(name="Off" enabled="false" x="99")"), String::npos);
        EXPECT_NE(saved.find(R"(text="Ignored")"), String::npos);
        EXPECT_NE(saved.find(R"(name="Lives")"), String::npos);
        EXPECT_NE(saved.find(R"(name="Score")"), String::npos);
        EXPECT_EQ(saved.find(R"(name="Gone")"), String::npos);
        EXPECT_NE(saved.find(R"(name="Hud" y="16" x="16")"), String::npos);
        // What the file loads as is what the document holds
        const String held = Snapshot();
        _document = MakeUnique<UIFileDocument>(_fileSystem, PoolString::Intern(kScreenPath));
        EXPECT_EQ(Snapshot(), held);
        EXPECT_EQ(Read("elements[1].name"), "\"Footer\"");
        EXPECT_FALSE(_document->HasUnsavedEdits());
    }

}  // namespace BECore::Tests
