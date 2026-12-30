// A node file as a document: read, written by address, undone and saved with no scene and no control service, over a content root of the test's own.

#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Config/XmlNode.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIElement.h>
#include <BECore/Widgets/ContentFindings.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/TestText.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // Written by hand: a comment block, its own attribute order, an explicit default and a component this program does not know
        constexpr const char* kNode = R"(<?xml version="1.0" encoding="UTF-8"?>
<!--
  The box the tests edit.
-->
<node name="Box" layer="1" contentVersion="{}">
  <components>
    <!-- where it is -->
    <component type="TransformComponent" y="20" x="10" z="0" />
    <component type="RectComponent" width="30" height="40" />
    <component type="QuadRendererComponent">
      <color r="1" g="2" b="3" a="4" />
    </component>
    <component type="ParticleEmitterComponent">
      <effect rate="10" burstCount="5" />
    </component>
    <component type="UICanvasComponent" space="SceneView">
      <elements>
        <!-- the score, top left -->
        <element type="UIElement" name="Score" x="12" y="8" width="160" height="24" />
      </elements>
    </component>
    <component type="SomeoneElsesComponent" power="9" />
  </components>
  <children>
    <node name="Lid">
      <components>
        <component type="TransformComponent" x="1" y="2" />
      </components>
    </node>
    <node name="Tag" layer="2" />
  </children>
</node>
)";

        // Nests an instance written without a name, a reference to a file that is not there and one to itself
        constexpr const char* kNesting = R"(<node name="Box" contentVersion="{}">
	<components>
		<component type="TransformComponent" x="10" />
	</components>
	<children>
		<!-- the badge, moved right -->
		<node ref="nodes/Badge">
			<!-- kept -->
			<components>
				<component type="TransformComponent" x="5" />
			</components>
		</node>
		<!-- not made yet -->
		<node ref="nodes/Missing" />
		<node ref="nodes/Box" />
	</children>
</node>
)";

        constexpr const char* kBadge = R"(<node name="Badge" contentVersion="{}"><components><component type="TransformComponent" x="1" y="{}"/></components></node>)";

        constexpr StringView kTransform = "TransformComponent";
        constexpr StringView kQuad = "QuadRendererComponent";

        PropertyValue Number(int64_t value) {
            return PropertyValue(std::in_place_type<int64_t>, value);
        }

        PropertyValue Flag(bool value) {
            return PropertyValue(std::in_place_type<bool>, value);
        }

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

        /// Its patch edits nothing, so the file never loads as the document does after it
        class UnpatchedNodeFileDocument final : public NodeFileDocument {
        public:
            using NodeFileDocument::NodeFileDocument;

        private:
            void PatchRoot(pugi::xml_node /*root*/, StringView /*current*/, StringView /*base*/) override {}

        public:
            using XmlFileDocument::DryRunSave;
        };

        /// Makes the edits of a shape that no leaf write says: the test gives the form
        class FormEditedNodeFileDocument final : public NodeFileDocument {
        public:
            using NodeFileDocument::NodeFileDocument;

            [[nodiscard]] String Form() const {
                return String(GetForm());
            }

            void Change(String form) {
                Commit(std::move(form), "Change the shape");
            }
        };

    }  // namespace

    class NodeFileDocumentTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _folder = TestTempDirectory("BagiEngineNodeFileDocumentTest");
            RemoveDirectory(_folder);
            _original = Format(kNode, kContentVersion);
            WriteFile(File(), _original);
            _fileSystem.AddContentRoot(_folder / "root");
        }

        void TearDown() override {
            RemoveDirectory(_folder);
        }

        Path File() const {
            return _folder / "root" / "config" / "nodes" / "Box.xml";
        }

        Path BadgeFile() const {
            return _folder / "root" / "config" / "nodes" / "Badge.xml";
        }

        void WriteBadge(int y = 2) const {
            WriteFile(BadgeFile(), Format(kBadge, kContentVersion, y));
        }

        /// The node file `nodes/@p name`: @p nodes nodes one below another, with @p inside below the deepest one
        void WriteNodeChain(StringView name, size_t nodes, StringView inside) const {
            String text(inside);
            for (size_t level = 0; level < nodes; ++level) {
                text = Format(R"(<node name="n"{}><children>{}</children></node>)", level + 1 == nodes ? Format(" contentVersion=\"{}\"", kContentVersion) : String(), text);
            }
            WriteFile(_folder / "root" / "config" / "nodes" / Format("{}.xml", name), text);
        }

        /// The file becomes the one that nests the badge. Use through ASSERT_NO_FATAL_FAILURE
        void StartNesting() {
            _original = Format(kNesting, kContentVersion);
            WriteFile(File(), _original);
            WriteBadge();
            Start();
        }

        Path OverlayFile() const {
            return _folder / "overlay" / "config" / "nodes" / "Box.xml";
        }

        /// The document, with the content overlay when @p overlay. Use through ASSERT_NO_FATAL_FAILURE
        void Start(bool overlay = false) {
            if (overlay) {
                ASSERT_TRUE(_fileSystem.SetContentOverlay(_folder / "overlay"));
            }
            _fileSystem.Initialize();
            _document = MakeUnique<NodeFileDocument>(_fileSystem, "nodes/Box"_intern);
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

        /// Empty, or the code of the refusal
        String Write(const ContentAddress& address, const PropertyValue& value) {
            const std::expected<void, ControlError> written = _document->Set(address, value);
            return written ? String() : String(written.error().code);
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

        Optional<EditResult> Undo() {
            const auto result = _document->Undo();
            return result ? Optional<EditResult>(*result) : Optional<EditResult>();
        }

        Optional<EditResult> Redo() {
            const auto result = _document->Redo();
            return result ? Optional<EditResult>(*result) : Optional<EditResult>();
        }

        Path _folder;
        String _original;
        FileSystem _fileSystem;
        UniquePtr<NodeFileDocument> _document;
    };

    TEST_F(NodeFileDocumentTest, TheNodeAndTheNodesBelowItAreReadByPath) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Read(At("x", kTransform)), "10.0");
        EXPECT_EQ(Read(At("x", kTransform, "Lid")), "1.0");
        EXPECT_EQ(Read(At("name")), "\"Box\"");
        EXPECT_EQ(Read(At("layer", {}, "Tag")), "2");
        String snapshot;
        JsonWriter writer(snapshot);
        ASSERT_TRUE(_document->WriteSnapshot(At("color", kQuad), writer).has_value());
        EXPECT_EQ(snapshot, R"({"a":4,"b":3,"g":2,"r":1})");

        EXPECT_EQ(Read(At("layer", {}, "Nobody")), "node_not_found");
        EXPECT_EQ(Read(At("x", "ClipRectComponent")), "component_not_found");
        ContentAddress byId = At("layer");
        byId.node = SceneNodeRef{String(), 7};
        EXPECT_EQ(Read(byId), "invalid_params");
        EXPECT_EQ(Write(At("name"), PropertyValue(std::in_place_type<String>, "Chest")), "read_only");

        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_TRUE(Save().empty());
        EXPECT_EQ(ReadFile(File()), _original);
    }

    TEST_F(NodeFileDocumentTest, ASaveChangesTheLineOfTheEditedFieldAlone) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_EQ(Write(At("x", kTransform), Number(77)), "");
        EXPECT_TRUE(_document->HasUnsavedEdits());
        EXPECT_TRUE(_document->GetInfo().dirty);
        EXPECT_EQ(ReadFile(File()), _original);

        EXPECT_TRUE(Save().empty());
        EXPECT_EQ(ChangedLines(_original, ReadFile(File())), (Vector<String>{R"(    <component type="TransformComponent" y="20" x="77" z="0" />)"}));
        EXPECT_FALSE(_document->HasUnsavedEdits());
    }

    TEST_F(NodeFileDocumentTest, ASaveOfAChangedShapeRemovesWhatWentAndKeepsTheLayoutOfTheRest) {
        _fileSystem.Initialize();
        FormEditedNodeFileDocument document(_fileSystem, "nodes/Box"_intern);
        ASSERT_TRUE(document.Get(At("x", kTransform)));
        String form = document.Form();
        form = Replaced(form, R"(<component type="RectComponent" width="30" height="40"/>)", "");
        form = Replaced(form, R"(<node name="Tag" layer="2"/>)", "");
        document.Change(form);

        const std::expected<Vector<String>, ControlError> saved = document.Save();
        ASSERT_TRUE(saved) << saved.error().message.c_str();
        EXPECT_TRUE(saved->empty()) << "a note: " << (saved->empty() ? "" : saved->front().c_str());

        String expected = Replaced(_original, "    <component type=\"RectComponent\" width=\"30\" height=\"40\" />\n", "");
        expected = Replaced(expected, "    <node name=\"Tag\" layer=\"2\" />\n", "");
        EXPECT_EQ(ReadFile(File()), expected);
    }

    TEST_F(NodeFileDocumentTest, AChangedFormIsOneStepThatAnUndoTakesBackAndASaveKeepsTheLayoutOf) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Read(At("x", kTransform)), "10.0");  // the first read

        const auto removeRect = [](NodeFormEdit& edit) { return RemoveComponent(edit.node, "RectComponent", 0); };
        const size_t steps = _document->PeekHistory().GetStepCount();
        ASSERT_TRUE(_document->ChangeForm({}, removeRect, "Remove the rect"));
        EXPECT_EQ(_document->PeekHistory().GetStepCount(), steps + 1);
        EXPECT_EQ(Read(At("width", "RectComponent")), "component_not_found");
        EXPECT_TRUE(_document->HasUnsavedEdits());

        EXPECT_EQ(Undo(), EditResult::Applied);
        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_EQ(Read(At("width", "RectComponent")), "30.0");

        ASSERT_TRUE(_document->Redo());
        EXPECT_TRUE(Save().empty());
        EXPECT_EQ(ReadFile(File()), Replaced(_original, "    <component type=\"RectComponent\" width=\"30\" height=\"40\" />\n", ""));
    }

    TEST_F(NodeFileDocumentTest, AChangedFormBelowTheNodeIsFoundByItsPathAndANodeThatHoldsNothingAnyMoreLosesItsList) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_TRUE(_document->ChangeForm(At("", {}, "Lid"), [](NodeFormEdit& edit) { return RemoveComponent(edit.node, "TransformComponent", 0); }, "Strip the lid"));
        EXPECT_TRUE(Save().empty());
        const String saved = ReadFile(File());
        EXPECT_EQ(saved.find("x=\"1\" y=\"2\""), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("<node name=\"Lid\""), String::npos);
        EXPECT_NE(saved.find("<!-- where it is -->"), String::npos);
    }

    TEST_F(NodeFileDocumentTest, ACanvasElementIsAddedAndRemovedThroughOneFormChangeEach) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Read(At("x", kTransform)), "10.0");
        const IntrusivePtr<SceneNode> fresh = [] {
            pugi::xml_document source;
            source.load_string(
                R"(<node name="Fresh"><components><component type="UICanvasComponent"><elements><element type="UIElement" name="Lives" width="9" height="9"/></elements></component></components></node>)");
            return DeserializeNode(source.document_element(), "test");
        }();
        const IntrusivePtr<UIElement> lives = Require(fresh->GetComponent<UICanvasComponent>())._elements.front();

        const auto add = [&](NodeFormEdit& edit) { return InsertElement(FindComponentElement(edit.node, "UICanvasComponent", 0), {}, lives, 1); };
        ASSERT_TRUE(_document->ChangeForm({}, add, "Add an element"));
        const auto remove = [](NodeFormEdit& edit) {
            const PoolString score = "Score"_intern;
            return RemoveElement(FindComponentElement(edit.node, "UICanvasComponent", 0), Span<const PoolString>(&score, 1));
        };
        ASSERT_TRUE(_document->ChangeForm({}, remove, "Remove an element"));
        EXPECT_EQ(_document->PeekHistory().GetStepCount(), 2U);

        EXPECT_TRUE(Save().empty());
        const String saved = ReadFile(File());
        EXPECT_NE(saved.find(R"(name="Lives")"), String::npos) << saved.c_str();
        EXPECT_EQ(saved.find(R"(name="Score")"), String::npos);
        EXPECT_EQ(Read(At("elements[0].name", "UICanvasComponent")), R"("Lives")");
    }

    TEST_F(NodeFileDocumentTest, AChangeThatIsRefusedOrDoesNotLoadRecordsNothing) {
        ASSERT_NO_FATAL_FAILURE(StartNesting());
        ASSERT_EQ(Read(At("x", kTransform)), "10.0");
        const size_t steps = _document->PeekHistory().GetStepCount();
        const auto nothing = [](NodeFormEdit& /*edit*/) { return StructureEdit{}; };

        // An instance of another node file cannot be spliced: its changes are overrides of its reference
        const auto instance = _document->ChangeForm(At("", {}, "Badge"), nothing, "Change the badge");
        ASSERT_FALSE(instance);
        EXPECT_EQ(instance.error().code, ControlErrors::kNotEditable);
        const auto missing = _document->ChangeForm(At("", {}, "Nobody"), nothing, "Change nobody");
        ASSERT_FALSE(missing);

        // A splice that says no
        const auto refused = _document->ChangeForm({}, [](NodeFormEdit& edit) { return RemoveComponent(edit.node, "RectComponent", 0); }, "Remove the rect");
        ASSERT_FALSE(refused);
        EXPECT_NE(refused.error().message.find("RectComponent"), String::npos);

        // A component of a class that does not exist loads as another one
        const auto unloadable = _document->ChangeForm(
            {},
            [](NodeFormEdit& edit) {
                edit.node.child("components").append_child("component").append_attribute("type").set_value("NoSuchComponent");
                return StructureEdit{};
            },
            "Add nothing known");
        ASSERT_FALSE(unloadable);

        // A splice that changes nothing
        ASSERT_TRUE(_document->ChangeForm({}, nothing, "Change nothing"));

        EXPECT_EQ(_document->PeekHistory().GetStepCount(), steps);
        EXPECT_FALSE(_document->HasUnsavedEdits());
    }

    TEST_F(NodeFileDocumentTest, ADefaultWrittenBackTakesTheAttributeOutOfTheElement) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_EQ(Write(At("x", kTransform), Number(0)), "");
        EXPECT_TRUE(Save().empty());

        EXPECT_EQ(ChangedLines(_original, ReadFile(File())), (Vector<String>{R"(    <component type="TransformComponent" y="20" z="0" />)"}));
    }

    TEST_F(NodeFileDocumentTest, ChildNodesLayersEnabledAndCanvasRectsAreSaved) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_EQ(Write(At("x", kTransform, "Lid"), Number(5)), "");
        ASSERT_EQ(Write(At("layer", {}, "Tag"), Number(4)), "");
        ASSERT_EQ(Write(At("layer"), Number(3)), "");
        ASSERT_EQ(Write(At("enabled", kQuad), Flag(false)), "");
        ASSERT_EQ(Write(At("elements[0].style.x.value", "UICanvasComponent"), Number(40)), "");
        EXPECT_EQ(Read(At("enabled", kQuad)), "false");
        EXPECT_TRUE(Save().empty());

        const String saved = ReadFile(File());
        EXPECT_EQ(ChangedLines(_original, saved), (Vector<String>{
                                                      Format(R"(<node name="Box" layer="3" contentVersion="{}">)", kContentVersion),
                                                      R"(    <component type="QuadRendererComponent" enabled="false">)",
                                                      R"(        <element type="UIElement" name="Score" x="40" y="8" width="160" height="24" />)",
                                                      R"(        <component type="TransformComponent" x="5" y="2" />)",
                                                      R"(    <node name="Tag" layer="4" />)",
                                                  }));
    }

    TEST_F(NodeFileDocumentTest, AnEffectFieldRewritesTheEffectAndNothingAroundIt) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_EQ(Write(At("effect.burstCount", "ParticleEmitterComponent"), Number(8)), "");
        EXPECT_TRUE(Save().empty());

        const String saved = ReadFile(File());
        const size_t effect = _original.find("<effect");
        const StringView after = StringView(_original).substr(_original.find("</component>", effect));
        EXPECT_TRUE(StringView(saved).starts_with(StringView(_original).substr(0, effect))) << saved.c_str();
        EXPECT_TRUE(StringView(saved).ends_with(after)) << saved.c_str();
        NodeFileDocument fresh(_fileSystem, "nodes/Box"_intern);
        for (const auto& [path, value] : {Pair<StringView, int64_t>{"effect.burstCount", 8}, Pair<StringView, int64_t>{"effect.rate", 10}}) {
            const auto read = fresh.Get(At(path, "ParticleEmitterComponent"));
            ASSERT_TRUE(read.has_value()) << read.error().message.c_str();
            EXPECT_TRUE(*read == Number(value) || *read == PropertyValue(std::in_place_type<double>, static_cast<double>(value))) << String(path).c_str();
        }
    }

    TEST_F(NodeFileDocumentTest, AWriteIsOneStepAndAnUndoAfterASaveIsUnsavedAgain) {
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_EQ(Write(At("x", kTransform), Number(10)), "");  // the value it holds
        EXPECT_EQ(Undo(), EditResult::NothingToDo);

        ASSERT_EQ(Write(At("x", kTransform), Number(77)), "");
        ASSERT_EQ(Write(At("layer"), Number(3)), "");
        EXPECT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(Read(At("layer")), "1");
        EXPECT_EQ(Read(At("x", kTransform)), "77.0");
        EXPECT_TRUE(Save().empty());

        EXPECT_EQ(Undo(), EditResult::Applied);
        EXPECT_TRUE(_document->HasUnsavedEdits());
        EXPECT_EQ(Redo(), EditResult::Applied);
        EXPECT_FALSE(_document->HasUnsavedEdits());

        EXPECT_EQ(Undo(), EditResult::Applied);
        EXPECT_TRUE(Save().empty());
        EXPECT_EQ(ReadFile(File()), _original);
        EXPECT_EQ(Redo(), EditResult::Applied);
        EXPECT_EQ(Read(At("x", kTransform)), "77.0");
    }

    TEST_F(NodeFileDocumentTest, BytesPutBackAsTheFileLeaveTheHistoryAtItsSavedPoint) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Write(At("x", kTransform), Number(77)), "");
        ASSERT_EQ(Write(At("x", kTransform), Number(10)), "");  // two steps back to what the file holds

        ASSERT_TRUE(_document->RestoreFileText(_original).has_value());

        const CommandHistory& history = _document->PeekHistory();
        EXPECT_EQ(history.GetSavedPosition(), Optional<size_t>(history.GetPosition()));
    }

    TEST_F(NodeFileDocumentTest, APatchThatFallsShortRewritesTheNodeWholeWithANote) {
        ASSERT_NO_FATAL_FAILURE(Start());
        _document = MakeUnique<UnpatchedNodeFileDocument>(_fileSystem, "nodes/Box"_intern);
        ASSERT_EQ(Write(At("x", kTransform), Number(77)), "");

        const Vector<String> notes = Save();

        ASSERT_EQ(notes.size(), 1u);
        EXPECT_NE(notes.front().find("rewritten whole"), String::npos) << notes.front().c_str();
        EXPECT_FALSE(_document->HasUnsavedEdits());
        const String saved = ReadFile(File());
        EXPECT_NE(saved.find(Format(R"(contentVersion="{}")", kContentVersion)), String::npos) << saved.c_str();
        // The normal form: the order of reflection, no explicit default
        EXPECT_NE(saved.find(R"(<component type="TransformComponent" x="77" y="20" />)"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find(R"(<component type="RectComponent" width="30" height="40" />)"), String::npos) << saved.c_str();
        NodeFileDocument fresh(_fileSystem, "nodes/Box"_intern);
        String freshNode;
        String documentNode;
        JsonWriter freshWriter(freshNode);
        JsonWriter documentWriter(documentNode);
        ASSERT_TRUE(fresh.WriteSnapshot({}, freshWriter).has_value());
        ASSERT_TRUE(_document->WriteSnapshot({}, documentWriter).has_value());
        EXPECT_EQ(freshNode, documentNode);
        EXPECT_NE(freshNode.find(R"("x":77.0)"), String::npos) << freshNode.c_str();
    }

    TEST_F(NodeFileDocumentTest, WithAContentOverlayTheCopyTakesTheSaveAndTheCheckoutStays) {
        ASSERT_NO_FATAL_FAILURE(Start(/*overlay=*/true));

        ASSERT_EQ(Write(At("x", kTransform), Number(77)), "");
        EXPECT_TRUE(Save().empty());

        EXPECT_EQ(ReadFile(File()), _original);
        const String first = ReadFile(OverlayFile());
        EXPECT_EQ(ChangedLines(_original, first).size(), 1u);
        EXPECT_EQ(_document->GetInfo().file, String(OverlayFile().View()));
        // The copy is the file now: the next save edits it, and what was saved stays
        ASSERT_EQ(Write(At("layer"), Number(3)), "");
        EXPECT_TRUE(Save().empty());
        EXPECT_EQ(ChangedLines(first, ReadFile(OverlayFile())).size(), 1u);
        EXPECT_EQ(ReadFile(File()), _original);
    }

    TEST_F(NodeFileDocumentTest, AFileChangedWithNothingUnsavedIsReadAgainAndTheStepsGo) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Write(At("x", kTransform), Number(77)), "");
        EXPECT_TRUE(Save().empty());

        WriteFile(File(), Replaced(ReadFile(File()), R"(y="20")", R"(y="21")"));

        EXPECT_EQ(Read(At("y", kTransform)), "21.0");
        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_EQ(Undo(), EditResult::NothingToDo);
    }

    TEST_F(NodeFileDocumentTest, UnsavedEditsMoveOntoAChangedFileAndKeepWhatTheOtherWriterDid) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Write(At("x", kTransform), Number(77)), "");
        ASSERT_EQ(Write(At("x", kTransform, "Lid"), Number(5)), "");

        // Another attribute of an edited component, a rect as the Scene Editor writes it, and in the children another field of the edited node, a
        // component added to it and a change of the node next to it
        String theirs = Replaced(_original, R"(y="20")", R"(y="21")");
        theirs = Replaced(std::move(theirs), R"(x="12" y="8")", R"(x="13" y="9")");
        theirs = Replaced(std::move(theirs), R"(        <component type="TransformComponent" x="1" y="2" />)",
                          "        <component type=\"TransformComponent\" x=\"1\" y=\"6\" />\n        <component type=\"ClipRectComponent\" />");
        theirs = Replaced(std::move(theirs), R"(<node name="Tag" layer="2" />)", R"(<node name="Tag" layer="9" />)");
        WriteFile(File(), theirs);

        EXPECT_EQ(Read(At("x", kTransform)), "77.0");
        EXPECT_EQ(Read(At("y", kTransform)), "21.0");
        EXPECT_EQ(Read(At("x", kTransform, "Lid")), "5.0");
        EXPECT_EQ(Read(At("y", kTransform, "Lid")), "6.0");
        EXPECT_EQ(Read(At("layer", {}, "Tag")), "9");
        EXPECT_TRUE(_document->HasUnsavedEdits());
        EXPECT_EQ(Undo(), EditResult::NothingToDo);

        EXPECT_TRUE(Save().empty());
        String expected = Replaced(std::move(theirs), R"(x="10")", R"(x="77")");
        expected = Replaced(std::move(expected), R"(x="1" y="6")", R"(x="5" y="6")");
        EXPECT_EQ(ReadFile(File()), expected);
    }

    TEST_F(NodeFileDocumentTest, AFileThatIsGoneOrDoesNotLoadRefusesAndKeepsTheEdits) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Write(At("x", kTransform), Number(77)), "");

        for (const String& bad : {String(), String("<node name=\"Box\">"), String("<SceneManager />"), Format(R"(<node name="Box" contentVersion="{}" />)", kContentVersion + 1)}) {
            WriteFile(File(), bad);
            EXPECT_EQ(Read(At("x", kTransform)), "not_editable") << bad.c_str();
            const auto saved = _document->Save();
            ASSERT_FALSE(saved.has_value()) << bad.c_str();
            EXPECT_EQ(saved.error().code, "not_editable");
            EXPECT_EQ(ReadFile(File()), bad);
        }
        RemoveFileIfPresent(File());
        EXPECT_EQ(Read(At("x", kTransform)), "not_editable");
        EXPECT_FALSE(PathExists(File()));
        EXPECT_FALSE(Undo().has_value());

        WriteFile(File(), _original);
        EXPECT_EQ(Read(At("x", kTransform)), "77.0");
        EXPECT_TRUE(_document->HasUnsavedEdits());
    }

    TEST_F(NodeFileDocumentTest, TheHistoryIsMovedAlongByJumpToAndRowDirtyFollows) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ContentDocument& document = *_document;
        ASSERT_EQ(Write(At("x", kTransform), Number(77)), "");
        ASSERT_EQ(Write(At("layer"), Number(3)), "");

        const auto history = document.GetHistory();
        ASSERT_TRUE(history.has_value());
        ASSERT_NE(*history, nullptr);
        EXPECT_EQ((*history)->GetStepCount(), 2u);
        EXPECT_EQ((*history)->GetPosition(), 2u);

        EXPECT_EQ(document.JumpTo(0).value(), EditResult::Applied);
        EXPECT_EQ(Read(At("x", kTransform)), "10.0");
        EXPECT_EQ(Read(At("layer")), "1");
        EXPECT_FALSE(document.GetInfo().dirty);
        EXPECT_EQ(document.JumpTo(0).value(), EditResult::NothingToDo);

        EXPECT_EQ(document.JumpTo(2).value(), EditResult::Applied);
        EXPECT_EQ(Read(At("x", kTransform)), "77.0");
        EXPECT_EQ(Read(At("layer")), "3");
        EXPECT_TRUE(document.GetInfo().dirty);
        EXPECT_EQ(document.JumpTo(3).value(), EditResult::NothingToDo);
    }

    TEST_F(NodeFileDocumentTest, AChangedFileLeavesNoStepsToJumpToAndAGoneFileRefusesTheHistory) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ContentDocument& document = *_document;
        ASSERT_EQ(Write(At("x", kTransform), Number(77)), "");
        EXPECT_TRUE(Save().empty());

        WriteFile(File(), Replaced(ReadFile(File()), R"(y="20")", R"(y="21")"));
        const auto history = document.GetHistory();
        ASSERT_TRUE(history.has_value());
        EXPECT_EQ((*history)->GetStepCount(), 0u);
        EXPECT_EQ(document.JumpTo(1).value(), EditResult::NothingToDo);
        EXPECT_EQ(document.JumpTo(0).value(), EditResult::NothingToDo);

        RemoveFileIfPresent(File());
        const auto gone = document.GetHistory();
        ASSERT_FALSE(gone.has_value());
        EXPECT_EQ(gone.error().code, "not_editable");
        const auto jump = document.JumpTo(0);
        ASSERT_FALSE(jump.has_value());
        EXPECT_EQ(jump.error().code, "not_editable");
    }

    TEST_F(NodeFileDocumentTest, AnEmptyFileIsRefusedAtTheFirstRead) {
        WriteFile(File(), "");
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Read(At("layer")), "not_editable");
    }

    TEST_F(NodeFileDocumentTest, ANestedInstanceIsReadExpandedAndAWriteBelowItIsAnOverrideOfItsReference) {
        ASSERT_NO_FATAL_FAILURE(StartNesting());
        EXPECT_EQ(Read(At("x", kTransform, "Badge")), "5.0");
        EXPECT_EQ(Read(At("y", kTransform, "Badge")), "2.0");
        String snapshot;
        JsonWriter writer(snapshot);
        ASSERT_TRUE(_document->WriteSnapshot(At("", {}, "Badge"), writer).has_value());
        EXPECT_NE(snapshot.find("nodes/Badge"), String::npos) << snapshot.c_str();

        ASSERT_EQ(Write(At("y", kTransform, "Badge"), Number(7)), "");
        ASSERT_EQ(Write(At("x", kTransform), Number(11)), "");

        EXPECT_TRUE(Save().empty());
        // The broken references, the one to itself too, and every comment are the file's still
        const String saved = Replaced(Replaced(_original, R"(x="10")", R"(x="11")"), R"(x="5" />)", R"(x="5" y="7" />)");
        EXPECT_EQ(ReadFile(File()), saved);
        EXPECT_EQ(Undo(), EditResult::Applied) << "a save is not another writer's change";

        // Back to what the nested file says
        ASSERT_EQ(Write(At("y", kTransform, "Badge"), Number(2)), "");
        ASSERT_EQ(Write(At("x", kTransform, "Badge"), Number(1)), "");
        EXPECT_TRUE(Save().empty());
        const String text = ReadFile(File());
        EXPECT_EQ(text.find("y=\"7\""), String::npos) << text.c_str();
        EXPECT_EQ(text.find("x=\"5\""), String::npos) << text.c_str();
        EXPECT_NE(text.find("<!-- kept -->"), String::npos) << text.c_str();
        EXPECT_NE(text.find(R"(<node ref="nodes/Badge">)"), String::npos) << text.c_str();
        EXPECT_NE(text.find("nodes/Missing"), String::npos) << text.c_str();
    }

    TEST_F(NodeFileDocumentTest, ANestedFileChangedWhileEditsWaitIsTakenInAndASaveKeepsTheEditsAndTheComments) {
        ASSERT_NO_FATAL_FAILURE(StartNesting());
        ASSERT_EQ(Write(At("y", kTransform, "Badge"), Number(7)), "");
        ASSERT_EQ(Write(At("x", kTransform), Number(11)), "");

        // The nested file now says what one of the edits wrote
        WriteBadge(/*y=*/7);

        EXPECT_EQ(Read(At("y", kTransform, "Badge")), "7.0");
        EXPECT_EQ(Undo(), EditResult::NothingToDo);
        EXPECT_TRUE(Save().empty()) << "no rewrite of the node";
        EXPECT_EQ(ReadFile(File()), Replaced(_original, R"(x="10")", R"(x="11")"));

        WriteBadge(/*y=*/8);
        EXPECT_EQ(Read(At("y", kTransform, "Badge")), "8.0") << "read again with nothing unsaved too";
    }

    TEST_F(NodeFileDocumentTest, AFileThatLoadsCutByALimitIsNotSavedOver) {
        _original = Format(R"(<node name="Box" contentVersion="{}"><children><node ref="nodes/Nested"/></children></node>)", kContentVersion);
        WriteFile(File(), _original);
        // A nested file that is refused whole, and one that composes past the limit, where an override would remove what the cut left out
        WriteNodeChain("Nested", ReaderLimits::kMaxXmlNesting / 2 + 1, {});
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Write(At("layer"), Number(3)), "");
        const auto refused = _document->Save();
        ASSERT_FALSE(refused.has_value());
        EXPECT_NE(refused.error().message.find("size or nesting limit"), String::npos) << refused.error().message.c_str();
        EXPECT_EQ(ReadFile(File()), _original);

        WriteNodeChain("Nested", 100, R"(<node ref="nodes/Inner"/>)");
        WriteNodeChain("Inner", 100, {});
        _document = MakeUnique<NodeFileDocument>(_fileSystem, "nodes/Box"_intern);
        ASSERT_EQ(Write(At("layer", {}, "n/n/n"), Number(4)), "");
        EXPECT_FALSE(_document->Save().has_value());
        EXPECT_EQ(ReadFile(File()), _original);
    }

    TEST_F(NodeFileDocumentTest, AFormDeeperThanAFileMayBeIsNotSaved) {
        ASSERT_NO_FATAL_FAILURE(Start());
        FormEditedNodeFileDocument document(_fileSystem, "nodes/Box"_intern);
        ASSERT_EQ(document.Get(At("x", kTransform)).has_value(), true);
        String nodes;
        for (size_t level = 0; level < ReaderLimits::kMaxXmlNesting / 2; ++level) {
            nodes = Format(R"(<node name="n"><children>{}</children></node>)", nodes);
        }

        document.Change(Replaced(document.Form(), R"(<node name="Tag" layer="2"/>)", nodes));
        const auto saved = document.Save();

        ASSERT_FALSE(saved.has_value());
        EXPECT_NE(saved.error().message.find("nested deeper than"), String::npos) << saved.error().message.c_str();
        EXPECT_EQ(ReadFile(File()), _original);
    }

    TEST_F(NodeFileDocumentTest, EditsWaitWhileANestedFileTheyWereMadeAgainstDoesNotLoad) {
        ASSERT_NO_FATAL_FAILURE(StartNesting());
        ASSERT_EQ(Write(At("y", kTransform, "Badge"), Number(7)), "");

        RemoveFileIfPresent(BadgeFile());
        const auto saved = _document->Save();
        ASSERT_FALSE(saved.has_value());
        EXPECT_EQ(saved.error().code, "not_editable");
        EXPECT_NE(saved.error().message.find("nodes/Badge"), String::npos) << saved.error().message.c_str();
        EXPECT_EQ(ReadFile(File()), _original);

        WriteBadge();
        EXPECT_TRUE(Save().empty());
        EXPECT_EQ(ReadFile(File()), Replaced(_original, R"(x="5" />)", R"(x="5" y="7" />)"));
    }

    TEST_F(NodeFileDocumentTest, AReferenceThatDoesNotLoadKeepsItsOverridesThroughAnEditAndASave) {
        // A file that is not there, one that does not parse and the file itself
        constexpr const char* kReferences = R"(<node ref="nodes/Gone" name="Mine"><components><component type="RectComponent" width="7"/></components></node>)"
                                            R"(<node ref="nodes/Torn"><patch-set at-path="components[type=TransformComponent]" x="3"/></node>)"
                                            R"(<node ref="nodes/Box" name="Again"/>)";
        WriteFile(_folder / "root" / "config" / "nodes" / "Torn.xml", "<node name=\"Torn\"");
        _original = Format("<node name=\"Box\" contentVersion=\"{}\">\n\t<children>{}</children>\n</node>\n", kContentVersion, kReferences);
        WriteFile(File(), _original);
        ASSERT_NO_FATAL_FAILURE(Start());

        ASSERT_EQ(Write(At("layer"), Number(3)), "");
        EXPECT_TRUE(Save().empty());

        const String saved = ReadFile(File());
        for (const char* kept : {R"(<node ref="nodes/Gone" name="Mine">)", R"(width="7")", R"(<node ref="nodes/Torn">)", R"(x="3")", R"(<node ref="nodes/Box" name="Again")"}) {
            EXPECT_NE(saved.find(kept), String::npos) << "no " << kept << " in " << saved.c_str();
        }
    }

    TEST_F(NodeFileDocumentTest, AWholeRewriteThatWouldLoseAReferenceThatDoesNotLoadIsRefused) {
        _original = Format(R"(<node name="Box" contentVersion="{}"><children><node ref="nodes/Gone"/></children></node>)", kContentVersion);
        WriteFile(File(), _original);
        ASSERT_NO_FATAL_FAILURE(Start());
        auto document = MakeUnique<UnpatchedNodeFileDocument>(_fileSystem, "nodes/Box"_intern);
        UnpatchedNodeFileDocument& unpatched = *document;
        _document = std::move(document);
        ASSERT_EQ(Write(At("layer"), Number(3)), "");

        ContentFindings findings;
        ASSERT_TRUE(unpatched.DryRunSave(findings).has_value());
        const auto saved = _document->Save();

        ASSERT_FALSE(saved.has_value());
        EXPECT_EQ(saved.error().code, "save_failed");
        for (const char* named : {"nodes/Box", "nodes/Gone"}) {
            EXPECT_NE(saved.error().message.find(named), String::npos) << saved.error().message.c_str();
        }
        EXPECT_EQ(findings.GetErrorCount(), 1u);
        EXPECT_EQ(ReadFile(File()), _original);
        EXPECT_TRUE(_document->HasUnsavedEdits());
    }

    TEST_F(NodeFileDocumentTest, AWriteThatNoOverrideOfTheNestedReferenceCanSayIsRefused) {
        WriteFile(_folder / "root" / "config" / "nodes" / "Twins.xml",
                  Format(R"(<node name="Twins" contentVersion="{}"><children><node name="Dot"/><node name="Dot"/></children></node>)", kContentVersion));
        _original = Format(R"(<node name="Box" contentVersion="{}"><children><node ref="nodes/Twins" /></children></node>)", kContentVersion);
        WriteFile(File(), _original);
        ASSERT_NO_FATAL_FAILURE(Start());

        // The name reaches the first of the two alone
        EXPECT_EQ(Write(At("layer", {}, "Twins/Dot[1]"), Number(3)), "read_only");

        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_EQ(Read(At("layer", {}, "Twins/Dot[1]")), "0");
    }

    TEST_F(NodeFileDocumentTest, TheRevisionMovesWhenTheCurrentFormDoesAndForNothingElse) {
        ASSERT_NO_FATAL_FAILURE(Start());
        EXPECT_EQ(_document->PeekHistory().GetStepCount(), 0u);
        EXPECT_EQ(_document->MakeView(), nullptr);
        const uint64_t unread = _document->GetRevision();

        ASSERT_TRUE(_document->Refresh().has_value());
        const uint64_t read = _document->GetRevision();
        EXPECT_NE(read, unread);
        ASSERT_TRUE(_document->Refresh().has_value());
        EXPECT_EQ(Read(At("x", kTransform)), "10.0");
        EXPECT_EQ(_document->GetRevision(), read);

        ASSERT_EQ(Write(At("x", kTransform), Number(10)), "");  // the value it holds
        EXPECT_EQ(_document->GetRevision(), read);
        ASSERT_EQ(Write(At("x", kTransform), Number(77)), "");
        const uint64_t written = _document->GetRevision();
        EXPECT_NE(written, read);

        EXPECT_EQ(Undo(), EditResult::Applied);
        const uint64_t undone = _document->GetRevision();
        EXPECT_NE(undone, written);
        EXPECT_EQ(Redo(), EditResult::Applied);
        const uint64_t redone = _document->GetRevision();
        EXPECT_NE(redone, undone);
        EXPECT_EQ(_document->JumpTo(0).value(), EditResult::Applied);
        const uint64_t jumped = _document->GetRevision();
        EXPECT_NE(jumped, redone);
        EXPECT_EQ(Undo(), EditResult::NothingToDo);
        EXPECT_EQ(_document->GetRevision(), jumped);

        EXPECT_EQ(_document->JumpTo(1).value(), EditResult::Applied);
        EXPECT_TRUE(Save().empty());
        const uint64_t saved = _document->GetRevision();
        WriteFile(File(), Replaced(ReadFile(File()), R"(y="20")", R"(y="21")"));
        ASSERT_TRUE(_document->Refresh().has_value());
        EXPECT_NE(_document->GetRevision(), saved);
        const uint64_t changedOnDisk = _document->GetRevision();
        ASSERT_TRUE(_document->Refresh().has_value());
        EXPECT_EQ(_document->GetRevision(), changedOnDisk);
    }

    TEST_F(NodeFileDocumentTest, TheViewShowsAnUnsavedEditAndChangingItChangesNothing) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Write(At("x", kTransform), Number(77)), "");
        const uint64_t revision = _document->GetRevision();

        const IntrusivePtr<SceneNode> view = _document->MakeView();
        ASSERT_NE(view, nullptr);
        EXPECT_EQ(view->GetName(), "Box"_intern);
        ASSERT_NE(view->GetComponent<TransformComponent>(), nullptr);
        EXPECT_EQ(view->GetComponent<TransformComponent>()->GetPosition2D().x, 77.0f);
        view->GetComponent<TransformComponent>()->SetPosition2D({5.0f, 6.0f});
        view->SetLayer(9);

        EXPECT_EQ(Read(At("x", kTransform)), "77.0");
        EXPECT_EQ(Read(At("layer")), "1");
        EXPECT_EQ(_document->GetRevision(), revision);
        EXPECT_EQ(_document->PeekHistory().GetStepCount(), 1u);
    }

    TEST_F(NodeFileDocumentTest, SeveralLeavesOfOneComponentAreOneStepTheUndoTakesBackAndASaveWrites) {
        ASSERT_NO_FATAL_FAILURE(Start());

        const Vector<ContentWrite> writes{{"rotation.z", PropertyValue(std::in_place_type<double>, 0.5)}, {"rotation.w", PropertyValue(std::in_place_type<double>, 0.5)}, {"x", Number(77)}};
        const auto written = _document->SetMany(At({}, kTransform), Span<const ContentWrite>(writes.data(), writes.size()));
        ASSERT_TRUE(written.has_value()) << written.error().message.c_str();

        EXPECT_EQ(Read(At("x", kTransform)), "77.0");
        EXPECT_EQ(Read(At("rotation.z", kTransform)), "0.5");
        ASSERT_EQ(_document->PeekHistory().GetStepCount(), 1u);
        EXPECT_EQ(_document->PeekHistory().GetLabel(0), "Set 3 values");

        EXPECT_TRUE(Save().empty());
        const String saved = ReadFile(File());
        EXPECT_NE(saved.find("rotation"), String::npos) << saved.c_str();

        EXPECT_EQ(Undo(), EditResult::Applied);
        EXPECT_EQ(Read(At("x", kTransform)), "10.0");
        EXPECT_EQ(Read(At("rotation.z", kTransform)), "0.0");
        EXPECT_EQ(Undo(), EditResult::NothingToDo);
        EXPECT_EQ(Redo(), EditResult::Applied);
        EXPECT_EQ(Read(At("rotation.w", kTransform)), "0.5");
    }

    TEST_F(NodeFileDocumentTest, ARefusedLeafAmongSeveralChangesNothingAndRecordsNoStep) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(_document->Refresh().has_value());
        const uint64_t revision = _document->GetRevision();

        const Vector<ContentWrite> writes{{"layer", Number(3)}, {"name", PropertyValue(std::in_place_type<String>, "Chest")}};
        const auto written = _document->SetMany(At({}), Span<const ContentWrite>(writes.data(), writes.size()));

        ASSERT_FALSE(written.has_value());
        EXPECT_EQ(written.error().code, "read_only");
        EXPECT_EQ(Read(At("layer")), "1");
        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_EQ(_document->PeekHistory().GetStepCount(), 0u);
        EXPECT_EQ(_document->GetRevision(), revision);
    }

    TEST_F(NodeFileDocumentTest, ALeafBelowANestedInstanceThatNoOverrideCanSayRefusesTheWholeWrite) {
        WriteFile(_folder / "root" / "config" / "nodes" / "Twins.xml",
                  Format(R"(<node name="Twins" contentVersion="{}"><children><node name="Dot"/><node name="Dot"/></children></node>)", kContentVersion));
        _original = Format(R"(<node name="Box" contentVersion="{}"><children><node ref="nodes/Twins" /></children></node>)", kContentVersion);
        WriteFile(File(), _original);
        ASSERT_NO_FATAL_FAILURE(Start());

        const Vector<ContentWrite> writes{{"layer", Number(3)}};
        const auto written = _document->SetMany(At({}, {}, "Twins/Dot[1]"), Span<const ContentWrite>(writes.data(), writes.size()));

        ASSERT_FALSE(written.has_value());
        EXPECT_EQ(written.error().code, "read_only");
        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_EQ(_document->PeekHistory().GetStepCount(), 0u);
    }

    TEST_F(NodeFileDocumentTest, PeekingAtTheHistoryReadsNoFile) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Write(At("x", kTransform), Number(77)), "");
        const auto history = _document->GetHistory();
        ASSERT_TRUE(history.has_value());
        EXPECT_EQ(&_document->PeekHistory(), *history);

        // A GetHistory() would read the file and drop the steps of the old one
        WriteFile(File(), Replaced(_original, R"(y="20")", R"(y="21")"));
        EXPECT_EQ(_document->PeekHistory().GetStepCount(), 1u);
        ASSERT_TRUE(_document->GetHistory().has_value());
        EXPECT_EQ(_document->PeekHistory().GetStepCount(), 0u);
    }

    TEST_F(NodeFileDocumentTest, AFileThatCannotBeWrittenStaysUnsaved) {
        ASSERT_NO_FATAL_FAILURE(Start(/*overlay=*/true));
        ASSERT_EQ(Write(At("x", kTransform), Number(77)), "");
        MakeDirectory(OverlayFile());  // where the save would write

        const auto saved = _document->Save();

        ASSERT_FALSE(saved.has_value());
        EXPECT_EQ(saved.error().code, "save_failed");
        EXPECT_TRUE(_document->HasUnsavedEdits());
        EXPECT_EQ(ReadFile(File()), _original);
    }

    TEST_F(NodeFileDocumentTest, ASaveThatWouldBeOverTheSizeLimitIsRefused) {
        const auto padded = [this](size_t padding) {
            const String comment = Format("\n  <!--{}-->\n  <components>", String(padding, 'x'));
            return Replaced(_original, "\n  <components>", comment);
        };
        XmlDocument measured;
        ASSERT_TRUE(measured.LoadFromString(padded(0)));
        // Short of the limit by less than the edit below adds
        const size_t padding = ReaderLimits::kMaxXmlDocumentBytes - 2 - XmlDocument::CanonicalSize(measured.GetRoot().GetPugiNode());
        const String text = padded(padding);
        ASSERT_LE(text.size(), ReaderLimits::kMaxXmlDocumentBytes);
        WriteFile(File(), text);
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Write(At("x", kTransform), Number(1234567)), "");

        const auto saved = _document->Save();

        ASSERT_FALSE(saved.has_value());
        EXPECT_NE(saved.error().message.find("would be over"), String::npos) << saved.error().message.c_str();
        EXPECT_TRUE(_document->HasUnsavedEdits());
        EXPECT_TRUE(ReadFile(File()) == text) << "the file was written";
    }

    TEST_F(NodeFileDocumentTest, BytesPutBackThroughALinkKeepTheLink) {
        const Path target = _folder / "elsewhere" / "Box.xml";
        WriteFile(target, _original);
        ASSERT_TRUE(RemoveFile(File().View()).has_value());
        CreateSymlink(File(), target);
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_EQ(Write(At("x", kTransform), Number(77)), "");
        Save();
        ASSERT_TRUE(Undo().has_value());

        ASSERT_TRUE(_document->RestoreFileText(_original).has_value());

        EXPECT_TRUE(IsSymbolicLink(File().View()));
        EXPECT_EQ(ReadFile(target), _original);
    }

}  // namespace BECore::Tests
