// A node file as a document: what `doc_put`, `doc_list_insert` and `doc_list_remove` change in it, and how a save writes it, with no scene and no control service

#include <BECore/Config/ContentVersion.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // A comment the saves must keep, a skeleton (lists of plain values and of objects, one of them with a range, a read-only field) and a canvas with an element
        constexpr const char* kNode = R"(<?xml version="1.0" encoding="UTF-8"?>
<!-- the rig the tests edit -->
<node name="Rig" contentVersion="{}">
  <components>
    <!-- where it is -->
    <component type="TransformComponent" x="10" y="20" />
    <component type="SkeletonComponent" speed="2" />
    <component type="UICanvasComponent" space="SceneView">
      <elements>
        <!-- the score -->
        <element type="UIElement" name="Score" width="160" height="24" />
      </elements>
    </component>
  </components>
  <children>
    <node name="Lid" />
  </children>
</node>
)";

        // Nests the rig, so that an edit below it is an override of its reference
        constexpr const char* kNesting = R"(<node name="Holder" contentVersion="{}">
  <children>
    <!-- the rig, moved -->
    <node ref="nodes/Rig">
      <components>
        <component type="TransformComponent" x="5" />
      </components>
    </node>
  </children>
</node>
)";

        constexpr StringView kSkeleton = "SkeletonComponent";
        constexpr StringView kCanvas = "UICanvasComponent";

        ContentAddress At(StringView path, StringView component = {}, StringView node = {}) {
            ContentAddress address;
            address.path = String(path);
            if (!component.empty()) {
                address.component = String(component);
            }
            if (!node.empty()) {
                address.node = SceneNodeRef{String(node), 0};
            }
            return address;
        }

    }  // namespace

    class NodeFileDocumentEditTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _folder = TestTempDirectory("BagiEngineNodeFileDocumentEditTest");
            RemoveDirectory(_folder);
            _original = Format(kNode, kContentVersion);
            WriteFile(File("Rig"), _original);
            _fileSystem.AddContentRoot(_folder / "root");
        }

        void TearDown() override {
            RemoveDirectory(_folder);
        }

        Path File(StringView name) const {
            return _folder / "root" / "config" / "nodes" / Format("{}.xml", name).c_str();
        }

        /// The document of @p ref. Use through ASSERT_NO_FATAL_FAILURE
        void Start(StringView ref = "nodes/Rig") {
            _fileSystem.Initialize();
            _document = MakeUnique<NodeFileDocument>(_fileSystem, PoolString::Intern(ref));
        }

        void StartNesting() {
            WriteFile(File("Holder"), Format(kNesting, kContentVersion));
            Start("nodes/Holder");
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

        String Snapshot(const ContentAddress& address) {
            String text;
            JsonWriter writer(text);
            const std::expected<void, ControlError> written = _document->WriteSnapshot(address, writer);
            return written ? text : String(written.error().code);
        }

        /// `changed` or `same` for a put that was taken, or the code of the refusal
        String Put(const ContentAddress& address, StringView json) {
            JsonTape tape;
            EXPECT_TRUE(tape.Parse(json).has_value()) << String(json).c_str();
            const std::expected<bool, ControlError> changed = _document->Put(address, JsonView(tape, 0));
            return changed ? String(*changed ? "changed" : "same") : String(changed.error().code);
        }

        /// `<at> of <size>` of an insert that was taken, or the code of the refusal; @p json is the `value` when it is not empty
        String Insert(const ContentAddress& address, Optional<size_t> at, StringView type = {}, StringView json = {}) {
            JsonTape tape;
            Optional<JsonView> element;
            if (!json.empty()) {
                EXPECT_TRUE(tape.Parse(json).has_value()) << String(json).c_str();
                element = JsonView(tape, 0);
            }
            const std::expected<ListEditResult, ControlError> inserted = _document->ListInsert(address, at, type, element);
            return inserted ? Format("{} of {}", inserted->at, inserted->size) : String(inserted.error().code);
        }

        String Remove(const ContentAddress& address, size_t at) {
            const std::expected<ListEditResult, ControlError> removed = _document->ListRemove(address, at);
            return removed ? Format("{} of {}", removed->at, removed->size) : String(removed.error().code);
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

        size_t Steps() const {
            return _document->PeekHistory().GetStepCount();
        }

        Path _folder;
        String _original;
        FileSystem _fileSystem;
        UniquePtr<NodeFileDocument> _document;
    };

    TEST_F(NodeFileDocumentEditTest, AnElementIsInsertedIntoAListFieldOfAComponentAndTakenOutAsOneStepEach) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Read(At("speed", kSkeleton)), "2.0");
        const size_t steps = Steps();

        EXPECT_EQ(Insert(At("layers", kSkeleton), {}), "0 of 1");
        EXPECT_EQ(Put(At("layers[0].name", kSkeleton), "\"upper\""), "changed");
        EXPECT_EQ(Insert(At("layers", kSkeleton), 0), "0 of 2");
        EXPECT_EQ(Put(At("layers[0].name", kSkeleton), "\"lower\""), "changed");
        EXPECT_EQ(Steps(), steps + 4);
        EXPECT_EQ(Read(At("layers[0].name", kSkeleton)), "\"lower\"");
        EXPECT_EQ(Read(At("layers[1].name", kSkeleton)), "\"upper\"");

        EXPECT_EQ(Remove(At("layers", kSkeleton), 0), "0 of 1");
        EXPECT_EQ(Steps(), steps + 5);
        EXPECT_EQ(Read(At("layers[0].name", kSkeleton)), "\"upper\"");

        EXPECT_EQ(_document->Undo().value_or(EditResult::NothingToDo), EditResult::Applied);
        EXPECT_EQ(Read(At("layers[0].name", kSkeleton)), "\"lower\"");
        EXPECT_EQ(_document->Redo().value_or(EditResult::NothingToDo), EditResult::Applied);
        EXPECT_EQ(Read(At("layers[0].name", kSkeleton)), "\"upper\"");
        for (int i = 0; i < 5; ++i) {
            EXPECT_EQ(_document->Undo().value_or(EditResult::NothingToDo), EditResult::Applied);
        }
        EXPECT_EQ(Read(At("layers[0].name", kSkeleton)), "not_found");
        EXPECT_FALSE(_document->HasUnsavedEdits());
    }

    TEST_F(NodeFileDocumentEditTest, ASaveWritesAnInsertIntoAComponentAndKeepsTheCommentsAndTheOtherComponents) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Insert(At("layers", kSkeleton), {}), "0 of 1");
        ASSERT_EQ(Put(At("layers[0].clip", kSkeleton), "\"wave\""), "changed");
        ASSERT_EQ(Put(At("layers[0].name", kSkeleton), "\"upper\""), "changed");
        ASSERT_EQ(Insert(At("skins", kSkeleton), {}), "0 of 1");

        EXPECT_TRUE(Save().empty());

        const String saved = ReadFile(File("Rig"));
        EXPECT_NE(saved.find("<!-- the rig the tests edit -->"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("<!-- where it is -->"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("<!-- the score -->"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find(R"(<component type="TransformComponent" x="10" y="20" />)"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find(R"(name="upper")"), String::npos) << saved.c_str();
        // A document that reads the file anew holds what the edited one did
        EXPECT_FALSE(_document->HasUnsavedEdits());
        NodeFileDocument again(_fileSystem, "nodes/Rig"_intern);
        const std::expected<PropertyValue, ControlError> clip = again.Get(At("layers[0].clip", kSkeleton));
        ASSERT_TRUE(clip) << clip.error().message.c_str();
        EXPECT_EQ(Require(std::get_if<String>(&*clip)), "wave");
    }

    TEST_F(NodeFileDocumentEditTest, TheElementsOfACanvasTakeATypeAValueAndAPlaceAndAnElementHoldsOneComponentOfEachClass) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Insert(At("elements", kCanvas), {}, "UIElement", R"({"name":"Lives","width":"9"})"), "1 of 2");
        EXPECT_EQ(Insert(At("elements", kCanvas), 0, {}, R"({"type":"UIElement","name":"Coins"})"), "0 of 3");
        EXPECT_EQ(Insert(At("elements[2].children", kCanvas), {}, "UIElement"), "0 of 1");
        EXPECT_EQ(Read(At("elements[0].name", kCanvas)), "\"Coins\"");
        EXPECT_EQ(Read(At("elements[2].name", kCanvas)), "\"Lives\"");

        EXPECT_EQ(Insert(At("elements[1].components", kCanvas), {}, "UITextComponent", R"({"text":"Hi"})"), "0 of 1");
        EXPECT_EQ(Insert(At("elements[1].components", kCanvas), {}, "UITextComponent"), "component_exists");
        EXPECT_EQ(Insert(At("elements[1].components", kCanvas), {}, {}, R"({"type":"UITextComponent"})"), "component_exists");
        EXPECT_EQ(Read(At("elements[1].components[0].text", kCanvas)), "\"Hi\"");
        EXPECT_EQ(Remove(At("elements[1].components", kCanvas), 0), "0 of 0");

        EXPECT_TRUE(Save().empty());
        // A canvas whose list changed is written again whole, comments of that list included; what is around it stays
        const String saved = ReadFile(File("Rig"));
        EXPECT_NE(saved.find("<!-- where it is -->"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find(R"(name="Lives")"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find(R"(name="Coins")"), String::npos) << saved.c_str();
    }

    TEST_F(NodeFileDocumentEditTest, ARefusedListEditNamesItsCodeAndRecordsNoStepAndNoMark) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Read(At("speed", kSkeleton)), "2.0");
        const size_t steps = Steps();

        EXPECT_EQ(Insert(At("speed", kSkeleton), {}), "not_a_list");
        EXPECT_EQ(Insert(At("layers", kSkeleton), 4), "out_of_range");
        EXPECT_EQ(Insert(At("layers", kSkeleton), {}, {}, R"({"name":"a"})"), "type_mismatch");
        EXPECT_EQ(Insert(At("elements", kCanvas), {}, "UIElement", R"({"bogus":1})"), "invalid_params");
        EXPECT_EQ(Insert(At("elements", kCanvas), {}, "UIElement", R"({"width":[1]})"), "invalid_params");
        EXPECT_EQ(Insert(At("elements", kCanvas), {}, "UIWheel"), "unknown_type");
        EXPECT_EQ(Insert(At("elements", kCanvas), {}, "UIElement", R"({"type":"UIText"})"), "invalid_params");
        EXPECT_EQ(Insert(At("elements", kCanvas), {}, {}, R"({"type":"UIElement","enabled":false})"), "type_mismatch");
        EXPECT_EQ(Insert(At("layers", "ClipRectComponent"), {}), "component_not_found");
        EXPECT_EQ(Remove(At("layers", kSkeleton), 0), "out_of_range");
        EXPECT_EQ(Remove(At("speed", kSkeleton), 0), "not_a_list");

        EXPECT_EQ(Steps(), steps);
        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_TRUE(Save().empty());
        EXPECT_EQ(ReadFile(File("Rig")), _original);
    }

    TEST_F(NodeFileDocumentEditTest, ThePutOfAFieldReplacesItWholeAsOneStepAndAnEqualValueIsNoStep) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Read(At("speed", kSkeleton)), "2.0");
        const size_t steps = Steps();

        EXPECT_EQ(Put(At("layers", kSkeleton), R"([{"name":"a"},{"name":"b","weight":0.25}])"), "changed");
        EXPECT_EQ(Steps(), steps + 1);
        EXPECT_EQ(Read(At("layers[1].weight", kSkeleton)), "0.25");
        EXPECT_EQ(Put(At("layers", kSkeleton), R"([{"name":"a"},{"name":"b","weight":0.25}])"), "same");
        EXPECT_EQ(Steps(), steps + 1);
        // A key left out is the default
        EXPECT_EQ(Put(At("layers", kSkeleton), R"([{"name":"a"}])"), "changed");
        EXPECT_EQ(Snapshot(At("layers", kSkeleton)).find("\"b\""), String::npos);
        EXPECT_EQ(Put(At("skins", kSkeleton), R"(["x","y"])"), "changed");
        EXPECT_EQ(Put(At("elements", kCanvas), R"([{"type":"UIElement","name":"Only"}])"), "changed");
        EXPECT_EQ(Read(At("elements[0].name", kCanvas)), "\"Only\"");

        // A leaf is a `doc_set`
        EXPECT_EQ(Put(At("speed", kSkeleton), "3"), "changed");
        EXPECT_EQ(Put(At("speed", kSkeleton), "3"), "same");
        EXPECT_EQ(Read(At("speed", kSkeleton)), "3.0");

        EXPECT_EQ(_document->Undo().value_or(EditResult::NothingToDo), EditResult::Applied);
        EXPECT_EQ(Read(At("speed", kSkeleton)), "2.0");
        EXPECT_EQ(_document->Undo().value_or(EditResult::NothingToDo), EditResult::Applied);
        EXPECT_EQ(Read(At("elements[0].name", kCanvas)), "\"Score\"");
        EXPECT_EQ(_document->Redo().value_or(EditResult::NothingToDo), EditResult::Applied);
        EXPECT_EQ(Read(At("elements[0].name", kCanvas)), "\"Only\"");
    }

    TEST_F(NodeFileDocumentEditTest, ASaveWritesAPutOfAFieldAndKeepsTheCommentsOfTheRest) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Put(At("layers", kSkeleton), R"([{"name":"a","clip":"wave"}])"), "changed");
        ASSERT_EQ(Put(At("elements", kCanvas), R"([{"type":"UIElement","name":"Only"}])"), "changed");

        EXPECT_TRUE(Save().empty());

        const String saved = ReadFile(File("Rig"));
        EXPECT_NE(saved.find("<!-- where it is -->"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find(R"(<component type="TransformComponent" x="10" y="20" />)"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find(R"(clip="wave")"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find(R"(name="Only")"), String::npos) << saved.c_str();
        EXPECT_EQ(saved.find(R"(name="Score")"), String::npos) << saved.c_str();
    }

    TEST_F(NodeFileDocumentEditTest, ARefusedPutNamesItsCodeAndChangesNothing) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Read(At("speed", kSkeleton)), "2.0");
        const size_t steps = Steps();

        EXPECT_EQ(Put(At("state", kSkeleton), "[]"), "read_only");
        EXPECT_EQ(Put(At("state", kSkeleton), R"([{"clip":"x"}])"), "read_only");
        EXPECT_EQ(Put(At("layers[0]", kSkeleton), R"({"name":"a"})"), "type_mismatch");
        EXPECT_EQ(Put(At("elements[0].components", kCanvas), "[]"), "type_mismatch");
        EXPECT_EQ(Put(At("type", kSkeleton), R"({"a":1})"), "type_mismatch");
        EXPECT_EQ(Put(At("layers", kSkeleton), R"([{"bogus":1}])"), "invalid_params");
        EXPECT_EQ(Put(At("layers", kSkeleton), R"([{"weight":2}])"), "invalid_params");
        EXPECT_EQ(Put(At("layers", kSkeleton), R"({"name":"a"})"), "invalid_params");
        EXPECT_EQ(Put(At("nothing", kSkeleton), "[]"), "not_found");
        EXPECT_EQ(Put(At("layers", "ClipRectComponent"), "[]"), "component_not_found");

        EXPECT_EQ(Steps(), steps);
        EXPECT_FALSE(_document->HasUnsavedEdits());
    }

    TEST_F(NodeFileDocumentEditTest, WithoutAComponentOnlyTheLayerIsPutAndAnotherListIsNotEditable) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Put(At("layer", {}, "Lid"), "4"), "changed");
        EXPECT_EQ(Read(At("layer", {}, "Lid")), "4");
        EXPECT_EQ(Put(At("components"), "[]"), "not_editable");
        EXPECT_EQ(Put(At("children"), "[]"), "not_editable");
        EXPECT_EQ(Insert(At("elements"), {}, "UIElement"), "not_editable");
        EXPECT_EQ(Remove(At("name"), 0), "not_editable");
    }

    TEST_F(NodeFileDocumentEditTest, AComponentIsAddedAtItsPlaceAndTakenOutAsOneStepEachAndASaveWritesTheFileWhereTheFormSays) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Read(At("x", "TransformComponent")), "10.0");
        const size_t steps = Steps();

        EXPECT_EQ(Insert(At("components"), {}, "RectComponent", R"({"width":30})"), "3 of 4");
        EXPECT_EQ(Insert(At("components"), 0, {}, R"({"type":"ClipRectComponent"})"), "0 of 5");
        EXPECT_EQ(Steps(), steps + 2);
        EXPECT_EQ(Read(At("width", "RectComponent")), "30.0");
        EXPECT_EQ(Insert(At("components", {}, "Lid"), {}, "TransformComponent"), "0 of 1");
        EXPECT_EQ(Insert(At("components"), {}, "RectComponent"), "component_exists");
        EXPECT_EQ(Insert(At("components"), 9, "BoxComponent"), "unknown_type");
        EXPECT_EQ(Insert(At("components"), 9, "QuadRendererComponent"), "out_of_range");
        EXPECT_EQ(Insert(At("components"), {}), "type_mismatch");
        EXPECT_EQ(Insert(At("components"), {}, "RectComponent", R"({"type":"ClipRectComponent"})"), "invalid_params");
        EXPECT_EQ(Insert(At("components"), {}, "QuadRendererComponent", R"({"bogus":1})"), "invalid_params");

        EXPECT_TRUE(Save().empty());
        const String saved = ReadFile(File("Rig"));
        EXPECT_LT(saved.find("<component type=\"ClipRectComponent\""), saved.find("<component type=\"TransformComponent\"")) << saved.c_str();
        EXPECT_LT(saved.find("<component type=\"UICanvasComponent\""), saved.find("<component type=\"RectComponent\"")) << saved.c_str();
        EXPECT_NE(saved.find("<!-- where it is -->"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("<!-- the score -->"), String::npos) << saved.c_str();

        EXPECT_EQ(Remove(At("components"), 0), "0 of 4");
        EXPECT_EQ(Remove(At("components"), 3), "3 of 3");
        EXPECT_EQ(Remove(At("components"), 9), "out_of_range");
        EXPECT_EQ(Read(At("width", "RectComponent")), "component_not_found");
        EXPECT_TRUE(Save().empty());
        EXPECT_EQ(ReadFile(File("Rig")).find("RectComponent"), String::npos);
        EXPECT_EQ(Remove(At("components", {}, "Lid"), 0), "0 of 0");
    }

    TEST_F(NodeFileDocumentEditTest, SeveralScriptsOfANodeAreAddedReachedAndTakenOutByTheirPlacesAndASaveKeepsTheirComments) {
        WriteFile(File("Actor"), Format(R"(<node name="Actor" contentVersion="{}">
  <components>
    <!-- walks -->
    <component type="ScriptComponent" script="walk" />
    <!-- hurts -->
    <component type="ScriptComponent" script="hurt" />
  </components>
</node>
)",
                                        kContentVersion));
        ASSERT_NO_FATAL_FAILURE(Start("nodes/Actor"));
        const auto script = [](size_t index) {
            ContentAddress address = At("script", "ScriptComponent");
            address.index = index;
            return address;
        };

        EXPECT_EQ(Insert(At("components"), 1, "ScriptComponent", R"({"script":"talk"})"), "1 of 3");
        EXPECT_EQ(Read(script(0)), R"("walk")");
        EXPECT_EQ(Read(script(1)), R"("talk")");
        EXPECT_TRUE(Save().empty());
        EXPECT_EQ(Put(script(2), R"("bite")"), "changed");
        EXPECT_EQ(Read(script(2)), R"("bite")");
        EXPECT_TRUE(Save().empty());
        String saved = ReadFile(File("Actor"));
        EXPECT_LT(saved.find("<!-- walks -->"), saved.find("script=\"talk\"")) << saved.c_str();
        EXPECT_LT(saved.find("script=\"talk\""), saved.find("<!-- hurts -->")) << saved.c_str();
        EXPECT_LT(saved.find("<!-- hurts -->"), saved.find("script=\"bite\"")) << saved.c_str();

        EXPECT_EQ(Remove(At("components"), 1), "1 of 2");
        EXPECT_EQ(Read(script(1)), R"("bite")");
        EXPECT_EQ(Remove(At("components"), 0), "0 of 1");
        EXPECT_TRUE(Save().empty());
        saved = ReadFile(File("Actor"));
        EXPECT_EQ(saved.find("walk"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("<!-- hurts -->"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("script=\"bite\""), String::npos) << saved.c_str();

        EXPECT_EQ(Insert(At("children"), {}, {}, R"({"name":"Arm","components":[{"type":"ScriptComponent","script":"a"},{"type":"ScriptComponent","script":"b"}]})"), "0 of 1");
        ContentAddress second = script(1);
        second.node = SceneNodeRef{"Arm", 0};
        EXPECT_EQ(Read(second), R"("b")");
    }

    TEST_F(NodeFileDocumentEditTest, TheComponentsOfANodeUndoAndRedoAsOneStepEach) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Insert(At("components"), {}, "RectComponent"), "3 of 4");
        ASSERT_EQ(Remove(At("components"), 0), "0 of 3");

        EXPECT_EQ(_document->Undo().value_or(EditResult::NothingToDo), EditResult::Applied);
        EXPECT_EQ(Read(At("x", "TransformComponent")), "10.0");
        EXPECT_EQ(_document->Undo().value_or(EditResult::NothingToDo), EditResult::Applied);
        EXPECT_EQ(Read(At("width", "RectComponent")), "component_not_found");
        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_EQ(_document->Redo().value_or(EditResult::NothingToDo), EditResult::Applied);
        EXPECT_EQ(Read(At("width", "RectComponent")), "1.0");
    }

    TEST_F(NodeFileDocumentEditTest, AChildIsAddedAtItsPlaceWithItsLayerAndComponentsAndTakenOutAsOneStepEach) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Read(At("layer", {}, "Lid")), "0");
        const size_t steps = Steps();

        EXPECT_EQ(Insert(At("children"), {}, {}, R"({"name":"Lock"})"), "1 of 2");
        EXPECT_EQ(Insert(At("children"), 0, {}, R"({"name":"Hinge","layer":3,"components":[{"type":"TransformComponent","x":4}]})"), "0 of 3");
        EXPECT_EQ(Steps(), steps + 2);
        EXPECT_EQ(Read(At("layer", {}, "Hinge")), "3");
        EXPECT_EQ(Read(At("x", "TransformComponent", "Hinge")), "4.0");
        EXPECT_EQ(Insert(At("children", {}, "Lid"), {}, {}, R"({"name":"Inner"})"), "0 of 1");
        EXPECT_EQ(Read(At("layer", {}, "Lid/Inner")), "0");

        EXPECT_EQ(Insert(At("children"), {}), "invalid_params");
        EXPECT_EQ(Insert(At("children"), {}, {}, R"({"layer":1})"), "invalid_params");
        EXPECT_EQ(Insert(At("children"), {}, {}, R"({"name":""})"), "invalid_params");
        EXPECT_EQ(Insert(At("children"), {}, {}, R"({"name":"Deep","children":[{"name":"Down"}]})"), "invalid_params");
        EXPECT_EQ(Insert(At("children"), {}, {}, R"({"name":"Odd","type":"NoSuchNode"})"), "unknown_type");
        EXPECT_EQ(Insert(At("children"), {}, {}, R"({"name":"Odd","layer":"high"})"), "invalid_params");
        EXPECT_EQ(Insert(At("children"), {}, {}, R"({"name":"Odd","components":[{"type":"RectComponent"},{"type":"RectComponent"}]})"), "component_exists");
        EXPECT_EQ(Insert(At("children"), 9, {}, R"({"name":"Odd"})"), "out_of_range");
        EXPECT_EQ(Steps(), steps + 3);

        EXPECT_TRUE(Save().empty());
        const String saved = ReadFile(File("Rig"));
        EXPECT_LT(saved.find("name=\"Hinge\""), saved.find("name=\"Lid\"")) << saved.c_str();
        EXPECT_LT(saved.find("name=\"Lid\""), saved.find("name=\"Lock\"")) << saved.c_str();
        EXPECT_NE(saved.find("<!-- the rig the tests edit -->"), String::npos) << saved.c_str();

        EXPECT_EQ(Remove(At("children"), 0), "0 of 2");
        EXPECT_EQ(Remove(At("children"), 1), "1 of 1");
        EXPECT_EQ(Remove(At("children"), 5), "out_of_range");
        EXPECT_EQ(Read(At("layer", {}, "Hinge")), "node_not_found");
        EXPECT_TRUE(Save().empty());
        EXPECT_EQ(ReadFile(File("Rig")).find("Hinge"), String::npos);
        EXPECT_EQ(_document->Undo().value_or(EditResult::NothingToDo), EditResult::Applied);
        EXPECT_EQ(Read(At("layer", {}, "Lock")), "0");
    }

    TEST_F(NodeFileDocumentEditTest, AChildBesideAnInstanceLeavesItAReferenceAndAnInstanceIsTakenOutByItsName) {
        ASSERT_NO_FATAL_FAILURE(StartNesting());
        ASSERT_EQ(Read(At("x", "TransformComponent", "Rig")), "5.0");

        EXPECT_EQ(Insert(At("children"), 0, {}, R"({"name":"Sign"})"), "0 of 2");
        EXPECT_EQ(Insert(At("children", {}, "Rig"), {}, {}, R"({"name":"Inner"})"), "not_editable");
        EXPECT_TRUE(Save().empty());
        const String saved = ReadFile(File("Holder"));
        EXPECT_NE(saved.find(R"(<node ref="nodes/Rig">)"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("<!-- the rig, moved -->"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find(R"(name="Sign")"), String::npos) << saved.c_str();

        EXPECT_EQ(Remove(At("children"), 1), "1 of 1");
        EXPECT_EQ(Read(At("x", "TransformComponent", "Rig")), "node_not_found");
        EXPECT_TRUE(Save().empty());
        EXPECT_EQ(ReadFile(File("Holder")).find("nodes/Rig"), String::npos);
        EXPECT_EQ(ReadFile(File("Rig")), _original);
    }

    TEST_F(NodeFileDocumentEditTest, AnEditBelowANodeFileInstanceIsAnOverrideOfItsReferenceAndTheComponentsOfTheNestedFileAreRead) {
        ASSERT_NO_FATAL_FAILURE(StartNesting());
        ASSERT_EQ(Read(At("x", "TransformComponent", "Rig")), "5.0");

        EXPECT_EQ(Insert(At("layers", kSkeleton, "Rig"), {}), "0 of 1");
        EXPECT_EQ(Put(At("layers[0].name", kSkeleton, "Rig"), "\"upper\""), "changed");
        EXPECT_EQ(Put(At("skins", kSkeleton, "Rig"), R"(["x"])"), "changed");

        EXPECT_TRUE(Save().empty());
        const String saved = ReadFile(File("Holder"));
        EXPECT_NE(saved.find(R"(<node ref="nodes/Rig">)"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("<!-- the rig, moved -->"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find(R"(name="upper")"), String::npos) << saved.c_str();
        // The nested file itself stays as it was
        EXPECT_EQ(ReadFile(File("Rig")), _original);
    }

}  // namespace BECore::Tests
