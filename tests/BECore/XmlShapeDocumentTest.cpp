// A hand-read XML file edited by the shape it is registered with: read, written by property path, put and listed, undone, checked and saved back
// into the file with no control service, over a folder of the test's own.

#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Widgets/ContentCheck.h>
#include <BECore/Widgets/ContentFindings.h>
#include <BECore/Widgets/XmlShapeDocument.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // A root with a wrapped list of groups (which nest a flat list of items) and a flat list of tags, as TextConfig and UIStrings are made
        const XmlShape& ItemShape() {
            static const XmlShape shape{.attributes = {{.name = "id", .kind = XmlAttributeKind::Integer, .required = true}, {.name = "label"}}};
            return shape;
        }

        const XmlShape& GroupShape() {
            static const XmlShape shape{.attributes = {{.name = "name", .required = true}, {.name = "weight", .kind = XmlAttributeKind::Unsigned, .range = XmlShapeRange{1, 1000}}},
                                        .lists = {{.name = "items", .element = "item", .shape = &ItemShape()}}};
            return shape;
        }

        const XmlShape& TagShape() {
            static const XmlShape shape{.attributes = {{.name = "text"}}};
            return shape;
        }

        const XmlShape& RootShape() {
            static const XmlShape shape{
                .attributes = {{.name = "name", .required = true}, {.name = "size", .kind = XmlAttributeKind::Integer, .range = XmlShapeRange{0, 100}}, {.name = "stamp", .readOnly = true}},
                .lists = {{.name = "groups", .element = "group", .wrapper = "groups", .shape = &GroupShape()}, {.name = "tags", .element = "tag", .shape = &TagShape()}}};
            return shape;
        }

        Vector<String> CheckConfig(const XmlShapeElement& root) {
            Vector<String> problems;
            if (const Vector<XmlShapeElement>* tags = root.FindList("tags")) {
                for (size_t i = 0; i < tags->size(); ++i) {
                    const String* text = (*tags)[i].FindAttribute("text");
                    if (text != nullptr && *text == "bad") {
                        problems.push_back(Format("tags[{}]: the text 'bad' is not allowed", i));
                    }
                }
            }
            return problems;
        }

        constexpr StringView kFile = R"(<?xml version="1.0" encoding="UTF-8"?>
<!-- the config the tests edit -->
<Cfg name="x" size="05" extra="1">
  <!-- kept by the file, not by the document -->
  <groups>
    <group name="a" weight="10">
      <item id="1" label="" />
      <!-- between the items -->
      <item id="2" />
    </group>
    <group name="b" />
  </groups>
  <tag text="t1" />
  <unknown />
  <tag text="t2" />
</Cfg>
)";

        constexpr StringView kBare = R"(<Cfg name="x" />
)";

        constexpr StringView kOneGroup = R"(<Cfg name="x">
  <groups>
    <group name="a" />
  </groups>
</Cfg>
)";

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

    class XmlShapeDocumentTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _folder = TestTempDirectory("BagiEngineXmlShapeDocumentTest");
            RemoveDirectory(_folder);
            _registry.Register({.stem = "Cfg", .rootElement = "Cfg", .shape = &RootShape(), .check = CheckConfig});
        }

        void TearDown() override {
            RemoveDirectory(_folder);
        }

        Path File() const {
            return _folder / "cfg.xml";
        }

        /// The document over a file of @p text. Use through ASSERT_NO_FATAL_FAILURE
        void Start(StringView text = kFile) {
            WriteFile(File(), text);
            _fileSystem.Initialize();
            const Path file = File();
            _document = MakeUnique<XmlShapeDocument>(_fileSystem, *_registry.FindByStem("Cfg"), String("Cfg"), String("config/Cfg.xml"), [file]() -> std::expected<Path, String> { return file; });
        }

        /// The value as JSON, or the code of the refusal
        String Read(StringView path) {
            const std::expected<PropertyValue, ControlError> value = _document->Get(At(path));
            if (!value) {
                return String(value.error().code);
            }
            String text;
            JsonWriter writer(text);
            WritePropertyValue(writer, *value);
            return text;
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

        /// `changed` or `same` for a put that was taken, else the code of the refusal
        String Put(StringView path, StringView json) {
            JsonTape tape;
            EXPECT_TRUE(tape.Parse(json).has_value());
            const std::expected<bool, ControlError> put = _document->Put(At(path), JsonView(tape, 0));
            return put ? String(*put ? "changed" : "same") : String(put.error().code);
        }

        /// `<at>/<size>` for an insert that was taken, else the code of the refusal; @p json is the element, none when empty
        String Insert(StringView path, Optional<size_t> at, StringView json = {}, StringView type = {}) {
            JsonTape tape;
            Optional<JsonView> element;
            if (!json.empty()) {
                EXPECT_TRUE(tape.Parse(json).has_value());
                element = JsonView(tape, 0);
            }
            const std::expected<ListEditResult, ControlError> inserted = _document->ListInsert(At(path), at, type, element);
            return inserted ? Format("{}/{}", inserted->at, inserted->size) : String(inserted.error().code);
        }

        String Remove(StringView path, size_t at) {
            const std::expected<ListEditResult, ControlError> removed = _document->ListRemove(At(path), at);
            return removed ? Format("{}/{}", removed->at, removed->size) : String(removed.error().code);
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

        String SaveError() {
            const std::expected<Vector<String>, ControlError> saved = _document->Save();
            return saved ? String("saved") : Format("{}: {}", saved.error().code, saved.error().message);
        }

        /// The lines the file has now that its first text did not
        Vector<String> Changed(StringView from = kFile) {
            return ChangedLines(from, ReadFile(File()));
        }

        Optional<EditResult> Undo() {
            const auto result = _document->Undo();
            return result ? Optional<EditResult>(*result) : Optional<EditResult>();
        }

        Optional<EditResult> Redo() {
            const auto result = _document->Redo();
            return result ? Optional<EditResult>(*result) : Optional<EditResult>();
        }

        Optional<EditResult> Jump(size_t position) {
            const auto result = _document->JumpTo(position);
            return result ? Optional<EditResult>(*result) : Optional<EditResult>();
        }

        Path _folder;
        FileSystem _fileSystem;
        XmlShapeRegistry _registry;
        UniquePtr<XmlShapeDocument> _document;
    };

    TEST_F(XmlShapeDocumentTest, TheFileIsReadByPropertyPathAndAnUnsetAttributeIsNotFound) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Read("name"), "\"x\"");
        EXPECT_EQ(Read("size"), "5");
        EXPECT_EQ(Read("stamp"), "not_found");
        EXPECT_EQ(Read("groups[0].items[0].label"), "\"\"");
        EXPECT_EQ(Read("groups[0].items[1].label"), "not_found");
        EXPECT_EQ(Read("groups[0].items[1].id"), "2");
        EXPECT_EQ(Read("tags[1].text"), "\"t2\"");
        EXPECT_EQ(Read("groups[1].items[0].id"), "not_found");
        EXPECT_EQ(Read("groups"), "not_a_value");
        EXPECT_EQ(Read("groups[0]"), "not_a_value");
        EXPECT_EQ(Read("extra"), "not_found");
        ContentAddress withNode = At("name");
        withNode.node = SceneNodeRef{String("n"), 0};
        const auto withNodeRead = _document->Get(withNode);
        ASSERT_FALSE(withNodeRead.has_value());
        EXPECT_EQ(withNodeRead.error().code, "invalid_params");

        EXPECT_EQ(Snapshot("tags"), R"([{"text":"t1"},{"text":"t2"}])");
        EXPECT_EQ(Snapshot("groups[0].items[1]"), R"({"id":2})");
        EXPECT_EQ(Snapshot("size"), "5");
        EXPECT_EQ(Snapshot("stamp"), "not_found");
        EXPECT_EQ(Snapshot(), R"({"name":"x","size":5,"groups":[{"name":"a","weight":10,"items":[{"id":1,"label":""},{"id":2}]},{"name":"b","items":[]}],"tags":[{"text":"t1"},{"text":"t2"}]})");
    }

    TEST_F(XmlShapeDocumentTest, AnUneditedSaveWritesNothing) {
        ASSERT_NO_FATAL_FAILURE(Start());
        EXPECT_EQ(Read("size"), "5");

        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_TRUE(Save().empty());
        EXPECT_EQ(ReadFile(File()), kFile);
    }

    TEST_F(XmlShapeDocumentTest, ALeafSetChangesTheLineOfTheEditedElementAlone) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_EQ(Write("groups[0].weight", Number(20)), "");
        ASSERT_EQ(Write("tags[1].text", Text("t9")), "");
        EXPECT_TRUE(_document->GetInfo().dirty);
        EXPECT_TRUE(Save().empty());

        // The comments, the unknown attribute and element, and the spelling `05` of the value nobody wrote are the file's own
        EXPECT_EQ(Changed(), (Vector<String>{R"(    <group name="a" weight="20">)", R"(  <tag text="t9" />)"}));
        EXPECT_FALSE(_document->GetInfo().dirty);
        EXPECT_EQ(Read("groups[0].weight"), "20");
    }

    TEST_F(XmlShapeDocumentTest, ARefusedWriteChangesNothing) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Write("size", Number(101)), "out_of_range");
        EXPECT_EQ(Write("size", Text("7")), "type_mismatch");
        EXPECT_EQ(Write("groups[0].weight", Number(0)), "out_of_range");
        EXPECT_EQ(Write("nope", Number(1)), "not_found");
        EXPECT_EQ(Write("groups[5].weight", Number(1)), "not_found");
        EXPECT_EQ(Write("groups", Number(1)), "not_a_value");
        EXPECT_EQ(Write("groups[0]", Number(1)), "not_a_value");
        EXPECT_EQ(Write("name", Text(String(20000, 'a'))), "out_of_range");

        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_EQ(_document->PeekHistory().GetStepCount(), 0u);
    }

    TEST_F(XmlShapeDocumentTest, AnOptionalAttributeIsMadeBySetAndLeftOutByAPutOfTheElement) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_EQ(Write("groups[0].items[1].label", Text("two")), "");
        ASSERT_EQ(Put("groups[0].items[0]", R"({"id":1})"), "changed");
        EXPECT_TRUE(Save().empty());

        EXPECT_EQ(Changed(), (Vector<String>{R"(      <item id="1" />)", R"(      <item id="2" label="two" />)"}));
        EXPECT_EQ(Read("groups[0].items[0].label"), "not_found");
    }

    TEST_F(XmlShapeDocumentTest, AnElementIsInsertedAtTheHeadTheMiddleAndTheEndOfAFlatList) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Insert("tags", 0, R"({"text":"head"})"), "0/3");
        EXPECT_EQ(Insert("tags", 2, R"({"text":"middle"})"), "2/4");
        EXPECT_EQ(Insert("tags", std::nullopt, R"({"text":"end"})"), "4/5");
        EXPECT_TRUE(Save().empty());

        EXPECT_EQ(Snapshot("tags"), R"([{"text":"head"},{"text":"t1"},{"text":"middle"},{"text":"t2"},{"text":"end"}])");
        const String file = ReadFile(File());
        EXPECT_NE(file.find("<!-- kept by the file, not by the document -->"), String::npos);
        EXPECT_NE(file.find("<unknown />"), String::npos);
        EXPECT_NE(file.find(R"(extra="1")"), String::npos);
        EXPECT_NE(file.find(R"(size="05")"), String::npos);
        // The new elements are made beside their neighbours, the elements that were there are not touched
        EXPECT_NE(file.find(R"(<tag text="t1" />)"), String::npos);
        EXPECT_LT(file.find(R"(text="head")"), file.find(R"(text="t1")"));
        EXPECT_LT(file.find(R"(text="t1")"), file.find(R"(text="middle")"));
        EXPECT_LT(file.find(R"(text="middle")"), file.find(R"(text="t2")"));
        EXPECT_LT(file.find(R"(text="t2")"), file.find(R"(text="end")"));
    }

    TEST_F(XmlShapeDocumentTest, AnElementIsInsertedIntoAWrappedListAndAStepKeepsTheCommentBetweenItems) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Insert("groups[0].items", 1, R"({"id":7,"label":"seven"})"), "1/3");
        EXPECT_EQ(Insert("groups", std::nullopt, R"({"name":"c","items":[{"id":3}]})"), "2/3");
        EXPECT_TRUE(Save().empty());

        EXPECT_EQ(Snapshot("groups[0].items"), R"([{"id":1,"label":""},{"id":7,"label":"seven"},{"id":2}])");
        EXPECT_EQ(Snapshot("groups[2]"), R"({"name":"c","items":[{"id":3}]})");
        const String file = ReadFile(File());
        EXPECT_NE(file.find("<!-- between the items -->"), String::npos);
        EXPECT_NE(file.find(R"(<item id="7" label="seven" />)"), String::npos);
        EXPECT_LT(file.find(R"(<group name="b" />)"), file.find(R"(<group name="c">)"));
    }

    TEST_F(XmlShapeDocumentTest, TheFirstElementOfAnEmptyListMakesTheWrapperAndTheLastRemovedLeavesIt) {
        ASSERT_NO_FATAL_FAILURE(Start(kBare));

        EXPECT_EQ(Insert("groups", std::nullopt, R"({"name":"a"})"), "0/1");
        EXPECT_EQ(Insert("tags", std::nullopt, R"({"text":"t"})"), "0/1");
        EXPECT_TRUE(Save().empty());
        const String made = ReadFile(File());
        EXPECT_NE(made.find("<groups>"), String::npos) << made.c_str();
        EXPECT_NE(made.find(R"(<group name="a" />)"), String::npos);
        EXPECT_NE(made.find(R"(<tag text="t" />)"), String::npos);

        EXPECT_EQ(Remove("groups", 0), "0/0");
        EXPECT_EQ(Remove("tags", 0), "0/0");
        EXPECT_TRUE(Save().empty());
        const String emptied = ReadFile(File());
        EXPECT_NE(emptied.find("groups"), String::npos) << "the wrapper stays: " << emptied.c_str();
        EXPECT_EQ(emptied.find("<group "), String::npos);
        EXPECT_EQ(emptied.find("<tag"), String::npos);
        EXPECT_EQ(Snapshot("groups"), "[]");
    }

    TEST_F(XmlShapeDocumentTest, ARemovedElementLeavesTheOthersAsTheyWere) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Remove("tags", 0), "0/1");
        EXPECT_EQ(Remove("groups[0].items", 0), "0/1");
        EXPECT_TRUE(Save().empty());

        EXPECT_EQ(Snapshot("tags"), R"([{"text":"t2"}])");
        EXPECT_EQ(Snapshot("groups[0].items"), R"([{"id":2}])");
        const String file = ReadFile(File());
        EXPECT_EQ(file.find(R"(text="t1")"), String::npos);
        EXPECT_NE(file.find(R"(<tag text="t2" />)"), String::npos);
        EXPECT_NE(file.find("<unknown />"), String::npos);
        EXPECT_NE(file.find("<!-- between the items -->"), String::npos);
    }

    TEST_F(XmlShapeDocumentTest, APutOfAnElementAndOfAListReplacesWhatThePathNames) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Put("groups[1]", R"({"name":"b2","weight":5,"items":[{"id":9}]})"), "changed");
        EXPECT_EQ(Put("tags", R"([{"text":"only"}])"), "changed");
        EXPECT_EQ(Put("groups[0].items", R"([])"), "changed");
        EXPECT_EQ(Put("size", "42"), "changed");
        EXPECT_TRUE(Save().empty());

        EXPECT_EQ(Snapshot("groups"), R"([{"name":"a","weight":10,"items":[]},{"name":"b2","weight":5,"items":[{"id":9}]}])");
        EXPECT_EQ(Snapshot("tags"), R"([{"text":"only"}])");
        EXPECT_EQ(Read("size"), "42");
        const String file = ReadFile(File());
        EXPECT_NE(file.find("<unknown />"), String::npos);
        EXPECT_EQ(Put("tags", R"([{"text":"only"}])"), "same");
        EXPECT_FALSE(_document->HasUnsavedEdits());
    }

    TEST_F(XmlShapeDocumentTest, APutIsStrictAndAllOrNothing) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Put("groups[1]", R"({"name":"b","colour":1})"), "not_found");
        EXPECT_EQ(Put("groups[1]", R"({"name":5})"), "type_mismatch");
        EXPECT_EQ(Put("groups[1]", R"({"weight":5})"), "not_found");
        EXPECT_EQ(Put("groups[1]", R"({"name":"b","weight":5000})"), "out_of_range");
        EXPECT_EQ(Put("tags", R"({"text":"t"})"), "type_mismatch");
        EXPECT_EQ(Put("tags", R"([{"text":"ok"},{"text":7}])"), "type_mismatch");
        EXPECT_EQ(Put("size", R"("x")"), "type_mismatch");
        EXPECT_EQ(Put("size", "1.5"), "type_mismatch");

        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_EQ(_document->PeekHistory().GetStepCount(), 0u);
    }

    TEST_F(XmlShapeDocumentTest, AnInsertThatNeedsAValueAnAtOrATypeIsRefusedWithItsCode) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Insert("groups", std::nullopt), "invalid_params");  // a group has a required name
        EXPECT_EQ(Insert("tags", std::nullopt), "2/3");               // a tag has no required attribute: a default element
        EXPECT_EQ(Insert("tags", std::nullopt, R"({"text":"t"})", "Tag"), "invalid_params");
        EXPECT_EQ(Insert("tags", 9, R"({"text":"t"})"), "out_of_range");
        EXPECT_EQ(Insert("size", std::nullopt, R"({"text":"t"})"), "not_a_list");
        EXPECT_EQ(Insert("groups[0]", std::nullopt, R"({"id":1})"), "not_a_list");
        EXPECT_EQ(Remove("tags", 3), "out_of_range");
        EXPECT_EQ(Remove("name", 0), "not_a_list");
        EXPECT_EQ(Remove("tags", 0), "0/2");
    }

    TEST_F(XmlShapeDocumentTest, AnInsertThenARemoveInOneSessionIsNoChangeAndWritesNothing) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_EQ(Insert("tags", 1, R"({"text":"x"})"), "1/3");
        EXPECT_TRUE(_document->HasUnsavedEdits());
        ASSERT_EQ(Remove("tags", 1), "1/2");

        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_TRUE(Save().empty());
        EXPECT_EQ(ReadFile(File()), kFile);
    }

    TEST_F(XmlShapeDocumentTest, EachWriteIsOneStepAndUndoAndRedoMoveTheCurrentForm) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Write("name", Text("y")), "");
        ASSERT_EQ(Insert("tags", std::nullopt, R"({"text":"z"})"), "2/3");
        ASSERT_EQ(_document->PeekHistory().GetStepCount(), 2u);

        EXPECT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(Snapshot("tags"), R"([{"text":"t1"},{"text":"t2"}])");
        EXPECT_EQ(Read("name"), "\"y\"");
        EXPECT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(Read("name"), "\"x\"");
        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_EQ(Redo(), EditResult::Applied);
        EXPECT_EQ(Read("name"), "\"y\"");
        EXPECT_EQ(Jump(2), EditResult::Applied);
        EXPECT_EQ(Snapshot("tags"), R"([{"text":"t1"},{"text":"t2"},{"text":"z"}])");
        EXPECT_TRUE(Save().empty());
        EXPECT_EQ(Snapshot("tags"), R"([{"text":"t1"},{"text":"t2"},{"text":"z"}])");
        // The document's own write is no change of the file, so the steps stay
        EXPECT_EQ(_document->PeekHistory().GetStepCount(), 2u);
    }

    TEST_F(XmlShapeDocumentTest, ACheckThatFailsKeepsTheFileAndTheEditsUntilItIsFixed) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Write("tags[0].text", Text("bad")), "");

        const String refused = SaveError();
        EXPECT_NE(refused.find("save_failed"), String::npos) << refused.c_str();
        EXPECT_NE(refused.find("tags[0]: the text 'bad' is not allowed"), String::npos) << refused.c_str();
        EXPECT_EQ(ReadFile(File()), kFile);
        EXPECT_TRUE(_document->HasUnsavedEdits());

        ASSERT_EQ(Write("tags[0].text", Text("good")), "");
        EXPECT_TRUE(Save().empty());
        EXPECT_EQ(Changed(), (Vector<String>{R"(  <tag text="good" />)"}));
    }

    TEST_F(XmlShapeDocumentTest, TheProblemsOfTheCheckAreSaveNoteErrorsOfContentValidate) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Write("tags[1].text", Text("bad")), "");

        ContentFindings findings;
        ContentCheckSources sources;
        ASSERT_TRUE(_document->Validate(sources, findings).has_value());

        ASSERT_EQ(findings.GetKept().size(), 1u);
        EXPECT_EQ(findings.GetKept()[0].kind, ContentFindingKind::SaveNote);
        EXPECT_EQ(findings.GetKept()[0].severity, ContentSeverity::Error);
        EXPECT_NE(findings.GetKept()[0].message.find("tags[1]"), String::npos);
        EXPECT_TRUE(_document->HasUnsavedEdits());
        EXPECT_EQ(ReadFile(File()), kFile);
    }

    TEST_F(XmlShapeDocumentTest, AChangedFileWinsOverUnsavedEditsAndTheNextSaveSaysSo) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Write("name", Text("y")), "");
        const String theirs = Replaced(String(kFile), R"(<tag text="t2" />)", R"(<tag text="theirs" />)");
        WriteFile(File(), theirs);

        EXPECT_EQ(Read("name"), "\"x\"");
        EXPECT_EQ(Read("tags[1].text"), "\"theirs\"");
        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_EQ(Undo(), EditResult::NothingToDo);

        const Vector<String> notes = Save();
        ASSERT_EQ(notes.size(), 1u);
        EXPECT_NE(notes.front().find("dropped"), String::npos) << notes.front().c_str();
        EXPECT_EQ(ReadFile(File()), theirs);
        EXPECT_TRUE(Save().empty());
    }

    TEST_F(XmlShapeDocumentTest, AChangeOfAReadOnlyValueAloneKeepsTheUnsavedEdits) {
        const String mine = Replaced(String(kFile), R"(extra="1")", R"(stamp="s1" extra="1")");
        ASSERT_NO_FATAL_FAILURE(Start(mine));
        ASSERT_EQ(Write("name", Text("y")), "");
        const String theirs = Replaced(mine, R"(stamp="s1")", R"(stamp="s2")");
        WriteFile(File(), theirs);

        EXPECT_EQ(Read("name"), "\"y\"");
        EXPECT_EQ(Read("stamp"), "\"s2\"");
        EXPECT_EQ(Undo(), EditResult::NothingToDo);
        EXPECT_TRUE(Save().empty());
        EXPECT_EQ(Changed(theirs), (Vector<String>{R"(<Cfg name="y" size="05" stamp="s2" extra="1">)"}));
    }

    TEST_F(XmlShapeDocumentTest, AChangeOfAValueAlongWithTheReadOnlyOneDropsTheUnsavedEdits) {
        const String mine = Replaced(String(kFile), R"(extra="1")", R"(stamp="s1" extra="1")");
        ASSERT_NO_FATAL_FAILURE(Start(mine));
        ASSERT_EQ(Write("name", Text("y")), "");
        WriteFile(File(), Replaced(Replaced(mine, R"(stamp="s1")", R"(stamp="s2")"), R"(text="t2")", R"(text="theirs")"));

        EXPECT_EQ(Read("name"), "\"x\"");
        EXPECT_FALSE(_document->HasUnsavedEdits());
        const Vector<String> notes = Save();
        ASSERT_EQ(notes.size(), 1u);
        EXPECT_NE(notes.front().find("dropped"), String::npos) << notes.front().c_str();
    }

    TEST_F(XmlShapeDocumentTest, AFileThatDoesNotLoadAsTheShapeSaysIsNotEditableWithThePlace) {
        const struct {
            StringView text;
            StringView reason;
        } cases[] = {
            {R"(<Cfg name="x"><groups><group name="a"><item id="one" /></group></groups></Cfg>)", "groups[0].items[0]"},
            {R"(<Cfg name="x" size="1.5" />)", "size"},
            {R"(<Other name="x"/>)", "root element"},
            {R"(<Cfg name="x">)", "parse"},
        };
        for (const auto& item : cases) {
            ASSERT_NO_FATAL_FAILURE(Start(item.text));
            const std::expected<PropertyValue, ControlError> read = _document->Get(At("name"));
            ASSERT_FALSE(read.has_value()) << String(item.text).c_str();
            EXPECT_EQ(read.error().code, "not_editable");
            EXPECT_NE(read.error().message.find(item.reason.data()), String::npos) << read.error().message.c_str();
        }
    }

    TEST_F(XmlShapeDocumentTest, AMissingRequiredAttributeOpensAndTheCheckIsLeftToTheCaller) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(<Cfg><groups><group weight="3" /></groups></Cfg>)"));

        EXPECT_EQ(Read("groups[0].weight"), "3");
        EXPECT_EQ(Read("name"), "not_found");
    }

    TEST_F(XmlShapeDocumentTest, AReadOnlyAttributeReadsAndRefusesEveryWriteThatChangesIt) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(<Cfg name="x" stamp="s1" />)"));

        EXPECT_EQ(Read("stamp"), "\"s1\"");
        EXPECT_EQ(Write("stamp", Text("s2")), "read_only");
        EXPECT_EQ(Put("stamp", R"("s2")"), "read_only");
        EXPECT_EQ(Put("", R"({"name":"x","stamp":"s2"})"), "read_only");
        EXPECT_EQ(Put("", R"({"name":"x"})"), "read_only");
        // The snapshot put back as it was read changes nothing, so it is taken
        EXPECT_EQ(Put("", R"({"name":"y","stamp":"s1","groups":[],"tags":[]})"), "changed");
        EXPECT_EQ(Read("name"), "\"y\"");
        EXPECT_EQ(Read("stamp"), "\"s1\"");
    }

    TEST_F(XmlShapeDocumentTest, TheSavedFileLoadsAsTheCurrentFormAndAnotherDocumentSeesIt) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Insert("groups[1].items", std::nullopt, R"({"id":5,"label":"five"})"), "0/1");
        ASSERT_EQ(Insert("tags", 0, R"({"text":"first"})"), "0/3");
        ASSERT_EQ(Write("size", Number(7)), "");
        const String expected = Snapshot();
        EXPECT_TRUE(Save().empty());

        ASSERT_NO_FATAL_FAILURE(Start(ReadFile(File())));
        EXPECT_EQ(Snapshot(), expected);
        EXPECT_FALSE(_document->HasUnsavedEdits());
    }

    TEST_F(XmlShapeDocumentTest, ThePatchOfAWholeFileOfChangesLoadsAsTheFormWheneverTheCountsDiffer) {
        ASSERT_NO_FATAL_FAILURE(Start(kOneGroup));

        // Head, tail and middle in turn, against a list that grows and shrinks
        ASSERT_EQ(Insert("groups", 0, R"({"name":"first"})"), "0/2");
        ASSERT_EQ(Insert("groups", 1, R"({"name":"second"})"), "1/3");
        EXPECT_TRUE(Save().empty());
        EXPECT_EQ(Snapshot("groups"), R"([{"name":"first","items":[]},{"name":"second","items":[]},{"name":"a","items":[]}])");

        ASSERT_EQ(Remove("groups", 1), "1/2");
        ASSERT_EQ(Put("groups[1]", R"({"name":"a2"})"), "changed");
        EXPECT_TRUE(Save().empty());
        EXPECT_EQ(Snapshot("groups"), R"([{"name":"first","items":[]},{"name":"a2","items":[]}])");

        ASSERT_EQ(Put("groups", R"([{"name":"n1"},{"name":"n2"},{"name":"n3"}])"), "changed");
        EXPECT_TRUE(Save().empty());
        EXPECT_EQ(Snapshot("groups"), R"([{"name":"n1","items":[]},{"name":"n2","items":[]},{"name":"n3","items":[]}])");
        ASSERT_EQ(Put("groups", R"([])"), "changed");
        EXPECT_TRUE(Save().empty());
        EXPECT_EQ(Snapshot("groups"), "[]");
    }

    TEST_F(XmlShapeDocumentTest, AnyReplacementOfAListIsSavedAsTheListAndLeavesWhatTheShapeDoesNotNameAlone) {
        const StringView lists[] = {
            R"([])",
            R"([{"text":"a"}])",
            R"([{"text":"t2"}])",
            R"([{"text":"t1"}])",
            R"([{"text":"t2"},{"text":"t1"}])",
            R"([{"text":"x"},{"text":"t1"},{"text":"y"},{"text":"t2"},{"text":"z"}])",
            R"([{"text":"t1"},{"text":"t1"},{"text":"t2"},{"text":"t2"}])",
            R"([{"text":"u"},{"text":"v"}])",
            R"([{"text":"t1"},{"text":"w"},{"text":"t2"}])",
        };
        for (const StringView list : lists) {
            ASSERT_NO_FATAL_FAILURE(Start());
            ASSERT_NE(Put("tags", list).find("changed"), String::npos) << String(list).c_str();
            // An element in the middle of a group that is edited at the same time as the group list grows
            ASSERT_EQ(Put("groups[0].items", R"([{"id":2},{"id":3}])"), "changed");
            ASSERT_EQ(Insert("groups", 0, R"({"name":"z"})"), "0/3");
            const String expected = Snapshot();
            EXPECT_TRUE(Save().empty()) << String(list).c_str();

            const String file = ReadFile(File());
            EXPECT_NE(file.find("<unknown />"), String::npos) << String(list).c_str();
            EXPECT_NE(file.find("<!-- kept by the file, not by the document -->"), String::npos);
            ASSERT_NO_FATAL_FAILURE(Start(file));
            EXPECT_EQ(Snapshot(), expected) << String(list).c_str();
        }
    }

    TEST_F(XmlShapeDocumentTest, TheRowNamesTheIdThePathAndTheFileASaveWrites) {
        ASSERT_NO_FATAL_FAILURE(Start());

        const EditorDocumentState row = _document->GetInfo();
        EXPECT_EQ(row.id, "config:Cfg");
        EXPECT_EQ(row.kind, EditorDocumentKind::Config);
        EXPECT_EQ(row.path, "config/Cfg.xml");
        EXPECT_EQ(row.file, String(File().View()));
        EXPECT_FALSE(row.dirty);
    }

}  // namespace BECore::Tests
