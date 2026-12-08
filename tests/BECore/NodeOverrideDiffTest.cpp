#include <BECore/NodeOverrideDiffTest.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Overrides/NodeOverrideDiff.h>
#include <BECore/Scene/Overrides/NodeOverridePatch.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Generated/NodeOverrideDiffTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // A canvas as a node file spells it: defaults left out, one element hidden by the file
        constexpr const char* kCanvas = R"(<component type="UICanvasComponent" visible="false"><elements>
  <element type="UIElement" name="Plate" x="1"><children>
    <element type="UIElement" name="Title"><components><component type="UITextComponent" text="A"/></components></element>
    <element type="UIElement" name="Seat"/>
    <element type="UIElement" name="Foot"/>
  </children></element>
  <element type="UIElement" name="Dim" visible="false"/>
</elements></component>)";

        void Parse(pugi::xml_document& out, StringView text) {
            const pugi::xml_parse_result result = out.load_buffer(text.data(), text.size());
            EXPECT_TRUE(result) << result.description() << ": " << String(text).c_str();
        }

        /// @p text with one occurrence of @p from replaced by @p to: the live side of a case, as an edit of the file's
        String Edited(StringView text, StringView from, StringView to) {
            String result(text);
            const size_t at = result.find(from.data(), 0, from.size());
            EXPECT_NE(at, String::npos) << String(from).c_str();
            if (at != String::npos) {
                result.replace(at, from.size(), to.data(), to.size());
            }
            return result;
        }

        size_t CountNamed(pugi::xml_node element, const char* name) {
            size_t count = 0;
            for (pugi::xml_node child = element.child(name); child; child = child.next_sibling(name)) {
                ++count;
            }
            return count;
        }

        pugi::xml_node PatchAt(pugi::xml_node element, const char* name, const char* path) {
            return element.find_child_by_attribute(name, kPatchPathAttribute.data(), path);
        }

        /// The normal form of the component @p element loads as
        void ComponentFields(pugi::xml_node element, pugi::xml_document& out) {
            const IntrusivePtr<IComponent> component = DeserializeComponent(element, "diff case");
            ASSERT_TRUE(component);
            XmlSerializer serializer;
            component->Serialize(serializer);
            out.append_copy(serializer.GetRootNode());
        }

        /// The normal form of the probe @p element loads as, read as strictly as a cook reads: an element nothing asks for fails it
        void ProbeFields(pugi::xml_node element, pugi::xml_document& out) {
            XmlDeserializer deserializer;
            deserializer.SetDiagnostics(DiagnosticsMode::Error);
            ASSERT_TRUE(deserializer.LoadFromXmlNode(XmlNode{element}));
            OverrideProbe probe;
            probe.Deserialize(deserializer);
            deserializer.FinishLoad();
            EXPECT_FALSE(deserializer.HasErrors()) << XmlFieldDiff::CompactText(element).c_str() << ": " << deserializer.GetErrors().front().errorMessage.c_str();
            XmlSerializer serializer;
            probe.Serialize(serializer);
            out.append_copy(serializer.GetRootNode());
        }

    }  // namespace

    /// Each case diffs a file element against a live one, applies the result to the file element and reads it back
    class NodeOverrideDiffTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        /// The override of the component the node file writes as @p file that gives the component @p live loads as
        pugi::xml_node DiffComponent(StringView file, StringView live, NodeOverrideDepth depth = NodeOverrideDepth::Deep) {
            pugi::xml_document target;
            pugi::xml_document wanted;
            Parse(target, file);
            Parse(wanted, live);
            const char* type = target.document_element().attribute("type").value();

            pugi::xml_document base;
            pugi::xml_document liveFields;
            ComponentFields(target.document_element(), base);
            ComponentFields(wanted.document_element(), liveFields);

            _out.reset();
            pugi::xml_node out = _out.append_child(kComponentElementName.data());
            const NodeOverrideTrees trees{base.document_element(), liveFields.document_element(), target.document_element()};
            const auto diffed = AppendNodeOverrideDiff(trees, TypeRegistry::GetInstance().Find(StringView{type}), depth, out);
            EXPECT_TRUE(diffed.has_value()) << diffed.error().c_str();

            pugi::xml_document node;
            node.append_child("node").append_child("components").append_copy(target.document_element());
            pugi::xml_document reference;
            pugi::xml_node entry = reference.append_child("node").append_child("components").append_copy(out);
            entry.prepend_attribute("type").set_value(type);
            String error;
            Vector<String> warnings;
            EXPECT_TRUE(ApplyNodeOverrides(node.document_element(), reference.document_element(), error, &warnings)) << error.c_str();
            EXPECT_TRUE(warnings.empty()) << (warnings.empty() ? "" : warnings.front().c_str());

            const pugi::xml_node applied = node.document_element().child("components").child("component");
            pugi::xml_document loaded;
            ComponentFields(applied, loaded);
            EXPECT_EQ(XmlFieldDiff::CompactText(loaded.document_element()), XmlFieldDiff::CompactText(liveFields.document_element())) << XmlFieldDiff::CompactText(_out.document_element()).c_str();
            ExpectNoUnreadElement(node.document_element());
            return _out.document_element();
        }

        /// The same for an OverrideProbe written as @p file
        pugi::xml_node DiffProbe(StringView file, StringView live) {
            pugi::xml_document target;
            pugi::xml_document wanted;
            Parse(target, file);
            Parse(wanted, live);
            pugi::xml_document base;
            pugi::xml_document liveFields;
            ProbeFields(wanted.document_element(), liveFields);
            // The base is read leniently: a case may hold an attribute that no load reads
            XmlDeserializer deserializer;
            EXPECT_TRUE(deserializer.LoadFromXmlNode(XmlNode{target.document_element()}));
            OverrideProbe loadedFile;
            loadedFile.Deserialize(deserializer);
            XmlSerializer serializer;
            loadedFile.Serialize(serializer);
            base.append_copy(serializer.GetRootNode());

            _out.reset();
            pugi::xml_node out = _out.append_child("probe");
            const NodeOverrideTrees trees{base.document_element(), liveFields.document_element(), target.document_element()};
            const auto diffed = AppendNodeOverrideDiff(trees, TypeRegistry::GetInstance().Find("OverrideProbe"), NodeOverrideDepth::Deep, out);
            EXPECT_TRUE(diffed.has_value()) << diffed.error().c_str();

            MergeOverrideFields(target.document_element(), out, "type");
            Vector<String> warnings;
            ApplyNodePatches(target.document_element(), out, warnings);
            EXPECT_TRUE(warnings.empty()) << (warnings.empty() ? "" : warnings.front().c_str());
            pugi::xml_document loaded;
            ProbeFields(target.document_element(), loaded);
            EXPECT_EQ(XmlFieldDiff::CompactText(loaded.document_element()), XmlFieldDiff::CompactText(liveFields.document_element())) << XmlFieldDiff::CompactText(_out.document_element()).c_str();
            return _out.document_element();
        }

        String Text() const {
            return XmlFieldDiff::CompactText(_out.document_element());
        }

    private:
        /// What a cook asks: no element or attribute of the applied node that its load does not read
        static void ExpectNoUnreadElement(pugi::xml_node node) {
            XmlDeserializer deserializer;
            deserializer.SetDiagnostics(DiagnosticsMode::Error);
            ASSERT_TRUE(deserializer.LoadFromXmlNode(XmlNode{node}));
            DeserializeNode(deserializer, "diff case");
            deserializer.FinishLoad();
            EXPECT_FALSE(deserializer.HasErrors()) << XmlFieldDiff::CompactText(node).c_str() << ": " << (deserializer.HasErrors() ? deserializer.GetErrors().front().errorMessage.c_str() : "");
        }

        pugi::xml_document _out;
    };

    TEST_F(NodeOverrideDiffTest, AnUnchangedObjectGivesNothing) {
        DiffComponent(kCanvas, kCanvas);

        EXPECT_EQ(Text(), "<component/>");
    }

    TEST_F(NodeOverrideDiffTest, OneDeepFieldIsOnePatchSetWithOneAttribute) {
        const String shown = Edited(kCanvas, R"(visible="false")", R"(visible="true")");

        DiffComponent(kCanvas, Edited(shown, R"(name="Seat")", R"(name="Seat" visible="false")"));

        EXPECT_EQ(Text(), R"(<component visible="true"><patch-set at-path="elements[Plate].children[Seat]" visible="false"/></component>)");
    }

    TEST_F(NodeOverrideDiffTest, AnAttributeTheLiveObjectNoLongerWritesLeavesNoElementBehind) {
        // The flat style of an element writes `visible` only when it hides; the applied file must not keep an element no reader asks for
        DiffComponent(kCanvas, Edited(kCanvas, R"(name="Dim" visible="false")", R"(name="Dim")"));

        EXPECT_EQ(Text(), R"(<component><patch-set at-path="elements[Dim]"><visible/></patch-set></component>)");
    }

    TEST_F(NodeOverrideDiffTest, ItemsOfANestedListAreRemovedAndAddedAtTheirPlace) {
        String live = Edited(kCanvas, R"(<element type="UIElement" name="Foot"/>)", R"(<element type="UIElement" name="Last"/>)");
        live = Edited(live, R"(<element type="UIElement" name="Seat"/>)", R"(<element type="UIElement" name="Mid"/><element type="UIElement" name="Seat"/>)");
        live = Edited(live, R"(<children>)", R"(<children><element type="UIElement" name="First"/>)");

        const pugi::xml_node out = DiffComponent(kCanvas, live);

        EXPECT_TRUE(PatchAt(out, "patch-remove", "elements[Plate].children[Foot]")) << Text().c_str();
        EXPECT_STREQ(PatchAt(out, "patch-add", "elements[Plate].children[First]").attribute("before").value(), "Title") << Text().c_str();
        EXPECT_STREQ(PatchAt(out, "patch-add", "elements[Plate].children[Mid]").attribute("after").value(), "Title") << Text().c_str();
        const pugi::xml_node last = PatchAt(out, "patch-add", "elements[Plate].children[Last]");
        ASSERT_TRUE(last) << Text().c_str();
        EXPECT_FALSE(last.attribute("after") || last.attribute("before")) << Text().c_str();
        EXPECT_EQ(CountNamed(out, "patch-set") + CountNamed(out, "elements"), 0u) << Text().c_str();
    }

    TEST_F(NodeOverrideDiffTest, AnItemOfAnotherTypeUnderTheSameKeyIsRemovedAndAdded) {
        const pugi::xml_node out = DiffComponent(kCanvas, Edited(kCanvas, R"(type="UIElement" name="Seat")", R"(type="UIPanel" name="Seat")"));

        EXPECT_TRUE(PatchAt(out, "patch-remove", "elements[Plate].children[Seat]")) << Text().c_str();
        EXPECT_STREQ(PatchAt(out, "patch-add", "elements[Plate].children[Seat]").child("element").attribute("type").value(), "UIPanel") << Text().c_str();
    }

    TEST_F(NodeOverrideDiffTest, AListWithoutAKeyOrInAnotherOrderIsWrittenWhole) {
        constexpr const char* kSeat = R"(<element type="UIElement" name="Seat"/>)";
        constexpr const char* kFoot = R"(<element type="UIElement" name="Foot"/>)";
        const String reordered = Edited(Edited(Edited(kCanvas, kSeat, "<swap/>"), kFoot, kSeat), "<swap/>", kFoot);
        const String unnamed = Edited(kCanvas, kFoot, R"(<element type="UIElement"/>)");
        const String twins = Edited(kCanvas, kFoot, kSeat);

        for (const String& live : {reordered, unnamed, twins}) {
            const pugi::xml_node out = DiffComponent(kCanvas, live);

            const pugi::xml_node set = PatchAt(out, "patch-set", "elements[Plate]");
            EXPECT_EQ(CountNamed(set.child("children"), "element"), 3u) << Text().c_str();
            EXPECT_EQ(CountNamed(out, "patch-set") + CountNamed(out, "patch-add") + CountNamed(out, "patch-remove"), 1u) << Text().c_str();
        }
    }

    TEST_F(NodeOverrideDiffTest, TheComponentsOfAnElementAreToldApartByType) {
        const String live = Edited(kCanvas, R"(<component type="UITextComponent" text="A"/>)", R"(<component type="UITextComponent" text="B"/><component type="UIInputClicker" action="Go"/>)");

        const pugi::xml_node out = DiffComponent(kCanvas, live);

        const pugi::xml_node set = PatchAt(out, "patch-set", "elements[Plate].children[Title].components[type=UITextComponent]");
        EXPECT_STREQ(set.attribute("text").value(), "B") << Text().c_str();
        EXPECT_TRUE(PatchAt(out, "patch-add", "elements[Plate].children[Title].components[type=UIInputClicker]")) << Text().c_str();
    }

    TEST_F(NodeOverrideDiffTest, AReflectedStructIsWalkedAndAMapIsToldApartByKey) {
        DiffProbe(R"(<probe><stats hp="3" armor="1"/><roles><entry key="a" hp="1"/><entry key="b" hp="2"/></roles></probe>)",
                  R"(<probe><stats hp="4" armor="1"/><roles><entry key="a" hp="9"/><entry key="c" hp="5"/></roles></probe>)");

        EXPECT_EQ(Text(), R"(<probe><patch-set at-path="stats" hp="4"/><patch-remove at-path="roles[key=b]"/><patch-set at-path="roles[key=a]" hp="9"/>)"
                          R"(<patch-add at-path="roles[key=c]"><entry key="c" hp="5" armor="0"/></patch-add></probe>)");
    }

    TEST_F(NodeOverrideDiffTest, AFieldWhoseElementTheFileLacksIsWrittenWholeOneLevelUp) {
        const pugi::xml_node out = DiffProbe(R"(<probe stats="no element"/>)", R"(<probe><stats hp="4"/></probe>)");

        EXPECT_STREQ(out.child("stats").attribute("hp").value(), "4") << Text().c_str();
        EXPECT_EQ(CountNamed(out, "patch-set"), 0u) << Text().c_str();
    }

    TEST_F(NodeOverrideDiffTest, AValueTypeThatIsNotRegisteredStaysWhole) {
        constexpr const char* kQuad = R"(<component type="QuadRendererComponent"><color r="1" g="2" b="3" a="255"/></component>)";
        pugi::xml_node out = DiffComponent(kQuad, Edited(kQuad, R"(g="2")", R"(g="9")"));
        EXPECT_STREQ(out.child("color").attribute("r").value(), "1") << Text().c_str();
        EXPECT_EQ(CountNamed(out, "patch-set"), 0u) << Text().c_str();

        constexpr const char* kTurned = R"(<component type="TransformComponent"><rotation x="0" y="0" z="0" w="1"/></component>)";
        out = DiffComponent(kTurned, Edited(kTurned, R"(z="0" w="1")", R"(z="1" w="0")"));
        EXPECT_STREQ(out.child("rotation").attribute("x").value(), "0") << Text().c_str();
        EXPECT_EQ(CountNamed(out, "patch-set"), 0u) << Text().c_str();
    }

    TEST_F(NodeOverrideDiffTest, WholeFieldsOnlyWritesTheDifferingFieldComplete) {
        const pugi::xml_node out = DiffComponent(kCanvas, Edited(kCanvas, R"(name="Seat")", R"(name="Seat" visible="false")"), NodeOverrideDepth::WholeFields);

        EXPECT_EQ(CountNamed(out.child("elements"), "element"), 2u) << Text().c_str();
        EXPECT_EQ(CountNamed(out, "patch-set"), 0u) << Text().c_str();
    }

}  // namespace BECore::Tests
