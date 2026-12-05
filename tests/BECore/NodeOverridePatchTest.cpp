#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/Overrides/NodeOverridePatch.h>
#include <BECore/Scene/Overrides/NodeOverridePath.h>
#include <Common/Printers.h>
#include <Common/Require.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kCanvas = R"(<component type="UICanvasComponent" visible="false"><elements>
  <element type="UIPanel" name="Plate"><children><element type="UILabel" name="Title"/><element type="UILabel" name="Foot"/></children></element>
  <element type="UIPanel" name="Dim" tag="old"><color r="1"/><margin l="1"/><margin l="2"/></element>
</elements></component>)";

        constexpr const char* kNode = R"(<node name="N"><components>
  <component type="TransformComponent" x="1"/>
  <component type="QuadRendererComponent"/>
</components><children>
  <node name="Label"><components><component type="TextComponent" text="a"/></components></node>
</children></node>)";

        pugi::xml_document Parse(const char* text) {
            pugi::xml_document doc;
            const pugi::xml_parse_result result = doc.load_string(text);
            EXPECT_TRUE(result) << result.description() << ": " << text;
            return doc;
        }

        String TextOf(const pugi::xml_document& doc) {
            return XmlFieldDiff::CompactText(doc.document_element());
        }

        String Normalized(const char* text) {
            return TextOf(Parse(text));
        }

        /// Applies the well formed patch elements @p patches to the document element of @p target
        Vector<String> Apply(pugi::xml_document& target, const char* patches) {
            const pugi::xml_document source = Parse(Format("<source>{}</source>", patches).c_str());
            String error;
            EXPECT_TRUE(CheckNodePatches(source.document_element(), error)) << error.c_str();
            Vector<String> warnings;
            ApplyNodePatches(target.document_element(), source.document_element(), warnings);
            return warnings;
        }

        bool Mentions(const String& text, StringView part) {
            return StringView{text}.find(part) != StringView::npos;
        }

    }  // namespace

    TEST(NodeOverridePatchTest, APathIsStepsWithOptionalSelectorsAndIsWrittenBackAsItWas) {
        constexpr const char* kText = "elements[Plate].children[v.1].components[type=TextComponent].rect";

        const auto path = ParseNodeOverridePath(kText);

        ASSERT_TRUE(path.has_value()) << path.error().c_str();
        ASSERT_EQ(path->size(), 4u);
        const NodeOverrideSelector named = Require((*path)[1].selector);
        EXPECT_EQ((*path)[1].field, "children");
        EXPECT_EQ(named.attribute, kOverrideKeyAttribute);
        EXPECT_EQ(named.value, "v.1");
        const NodeOverrideSelector typed = Require((*path)[2].selector);
        EXPECT_EQ(typed.attribute, "type");
        EXPECT_EQ(typed.value, "TextComponent");
        EXPECT_FALSE((*path)[3].selector.has_value());
        EXPECT_EQ(WriteNodeOverridePath(*path), kText);
    }

    TEST(NodeOverridePatchTest, AKeyWithAnEqualsSignIsWrittenWithItsAttribute) {
        const NodeOverrideStep step{.field = "elements", .selector = NodeOverrideSelector{.value = "a=b"}};

        const String text = WriteNodeOverridePath({&step, 1});

        const auto path = ParseNodeOverridePath(text);
        ASSERT_TRUE(path.has_value()) << path.error().c_str();
        const NodeOverrideSelector selector = Require((*path)[0].selector);
        EXPECT_EQ(selector.attribute, kOverrideKeyAttribute);
        EXPECT_EQ(selector.value, "a=b");
    }

    TEST(NodeOverridePatchTest, MalformedPathsAreRefused) {
        for (const char* text : {"", ".", "a.", ".a", "a..b", "a[", "a]", "a[]", "a[=x]", "a[name=]", "a[x]y", "a[x][y]", "a[[x]", "a[x]]", "[x]", "a b", "a[b c=d]", "1a", "a=b", "a/b"}) {
            const auto path = ParseNodeOverridePath(text);
            EXPECT_FALSE(path.has_value()) << "'" << text << "'";
        }
    }

    TEST(NodeOverridePatchTest, SetWritesTheFieldsOfTheElementAtThePath) {
        pugi::xml_document canvas = Parse(kCanvas);

        const Vector<String> warnings = Apply(canvas, R"(
<patch-set at-path="elements[Plate].children[Foot]" visible="false"/>
<patch-set at-path="elements[Dim]" color="1,2,3,4"><tag><v/></tag><margin l="3"/></patch-set>)");

        EXPECT_TRUE(warnings.empty());
        // A field is replaced whole, whichever spelling it had and gets
        EXPECT_EQ(TextOf(canvas), Normalized(R"(<component type="UICanvasComponent" visible="false"><elements>
  <element type="UIPanel" name="Plate"><children><element type="UILabel" name="Title"/><element type="UILabel" name="Foot" visible="false"/></children></element>
  <element type="UIPanel" name="Dim" color="1,2,3,4"><margin l="3"/><tag><v/></tag></element>
</elements></component>)"));
    }

    TEST(NodeOverridePatchTest, RemoveTakesTheElementAndKeepsTheEmptiedList) {
        pugi::xml_document canvas = Parse(kCanvas);

        const Vector<String> warnings = Apply(canvas, R"(
<patch-remove at-path="elements[Dim]"/>
<patch-remove at-path="elements[Plate].children[Title]"/>
<patch-remove at-path="elements[Plate].children[Foot]"/>)");

        EXPECT_TRUE(warnings.empty());
        EXPECT_EQ(TextOf(canvas), Normalized(R"(<component type="UICanvasComponent" visible="false"><elements>
  <element type="UIPanel" name="Plate"><children/></element>
</elements></component>)"));
    }

    TEST(NodeOverridePatchTest, AddPlacesTheItemAtTheAnchorOrAtTheEnd) {
        pugi::xml_document canvas = Parse(R"(<component><elements><element name="A"/><element name="B"/></elements></component>)");

        const Vector<String> warnings = Apply(canvas, R"(
<patch-add at-path="elements[End]"><element name="End"/></patch-add>
<patch-add at-path="elements[First]" before="A"><element name="First"/></patch-add>
<patch-add at-path="elements[AfterA]" after="A"><element name="AfterA"/></patch-add>
<patch-add at-path="elements[Chained]" after="name=AfterA"><element name="Chained"/></patch-add>)");

        EXPECT_TRUE(warnings.empty());
        EXPECT_EQ(
            TextOf(canvas),
            Normalized(
                R"(<component><elements><element name="First"/><element name="A"/><element name="AfterA"/><element name="Chained"/><element name="B"/><element name="End"/></elements></component>)"));
    }

    TEST(NodeOverridePatchTest, AddMakesTheListTheParentLacks) {
        pugi::xml_document canvas = Parse(R"(<component><elements><element name="A"/></elements></component>)");

        const Vector<String> warnings = Apply(canvas, R"(
<patch-add at-path="elements[A].children[Inner]"><element name="Inner"/></patch-add>
<patch-add at-path="elements[A].children[Inner].children[Deeper]"><element name="Deeper"/></patch-add>)");

        EXPECT_TRUE(warnings.empty());
        EXPECT_EQ(TextOf(canvas),
                  Normalized(
                      R"(<component><elements><element name="A"><children><element name="Inner"><children><element name="Deeper"/></children></element></children></element></elements></component>)"));
    }

    TEST(NodeOverridePatchTest, PathsOnANodeElementReachItsComponentsAndChildren) {
        pugi::xml_document node = Parse(kNode);

        const Vector<String> warnings = Apply(node, R"(
<patch-add at-path="components[type=TextComponent]"><component type="TextComponent" text="hi"/></patch-add>
<patch-remove at-path="components[type=QuadRendererComponent]"/>
<patch-set at-path="children[Label].components[type=TextComponent]" text="x"/>
<patch-add at-path="children[Label].children[Mark]"><node name="Mark"/></patch-add>)");

        EXPECT_TRUE(warnings.empty());
        EXPECT_EQ(TextOf(node), Normalized(R"(<node name="N"><components>
  <component type="TransformComponent" x="1"/>
  <component type="TextComponent" text="hi"/>
</components><children>
  <node name="Label"><components><component type="TextComponent" text="x"/></components><children><node name="Mark"/></children></node>
</children></node>)"));
    }

    TEST(NodeOverridePatchTest, ATargetThatIsNotThereIsOneWarningAndTheOtherPatchesApply) {
        pugi::xml_document canvas = Parse(R"(<component visible="true"><elements><element name="A"/></elements><twin/><twin/></component>)");

        const Vector<String> warnings = Apply(canvas, R"(
<patch-set at-path="elements[Gone]" x="1"/>
<patch-remove at-path="elements[A].children[Gone]"/>
<patch-add at-path="elements[Gone].children[B]"><element name="B"/></patch-add>
<patch-add at-path="elements[A]"><element name="A" x="2"/></patch-add>
<patch-set at-path="twin" x="1"/>
<patch-add at-path="twin[B]"><element name="B"/></patch-add>
<patch-add at-path="visible[B]"><element name="B"/></patch-add>
<patch-add at-path="elements[C]" after="Gone"><element name="C"/></patch-add>
<patch-set at-path="elements[A]" x="3"/>)");

        ASSERT_EQ(warnings.size(), 8u);
        EXPECT_TRUE(Mentions(warnings[0], "elements[Gone]")) << warnings[0].c_str();
        EXPECT_TRUE(Mentions(warnings[7], "'Gone'")) << warnings[7].c_str();
        // Only the item with the missing anchor and the last patch changed anything
        EXPECT_EQ(TextOf(canvas), Normalized(R"(<component visible="true"><elements><element name="A" x="3"/><element name="C"/></elements><twin/><twin/></component>)"));
    }

    TEST(NodeOverridePatchTest, AMalformedPatchIsRefusedAndAppliesNothing) {
        constexpr const char* kMalformed[] = {
            R"(<patch-move at-path="elements[Dim]"/>)",
            R"(<patch-set visible="true"/>)",
            R"(<patch-set at-path="elements[" visible="true"/>)",
            R"(<patch-set at-path="elements[Dim]"/>)",
            R"(<patch-set at-path="elements[Dim]" color="1,2,3,4"><color r="1"/></patch-set>)",
            R"(<patch-set at-path="elements[Dim]"><patch-remove at-path="margin"/></patch-set>)",
            R"(<patch-remove at-path="elements[Dim]" after="Plate"/>)",
            R"(<patch-remove at-path="elements[Dim]"><element/></patch-remove>)",
            R"(<patch-remove at-path="elements[Dim]">text</patch-remove>)",
            R"(<patch-add at-path="elements[X]" at="1"><element name="X"/></patch-add>)",
            R"(<patch-add at-path="elements[X]" after="Dim" before="Plate"><element name="X"/></patch-add>)",
            R"(<patch-add at-path="elements[X]" after="[Dim]"><element name="X"/></patch-add>)",
            R"(<patch-add at-path="elements"><element name="X"/></patch-add>)",
            R"(<patch-add at-path="elements[X]"/>)",
            R"(<patch-add at-path="elements[X]"><element name="X"/><element name="Y"/></patch-add>)",
            R"(<patch-add at-path="elements[X]"><element name="Y"/></patch-add>)",
            R"(<patch-add at-path="elements[type=X]"><element name="X"/></patch-add>)",
            R"(<patch-add at-path="children[X]"><node name="X" ref="nodes/Other"/></patch-add>)",
            R"(<patch-add at-path="children[X]"><node name="X"><children><node ref="nodes/Other"/></children></node></patch-add>)",
        };
        for (const char* patch : kMalformed) {
            pugi::xml_document canvas = Parse(kCanvas);
            const String before = TextOf(canvas);
            // A good patch first: the check of a source answers for every one of its patches
            const pugi::xml_document mixed = Parse(Format("<source><patch-set at-path=\"elements[Dim]\" x=\"1\"/>{}</source>", patch).c_str());
            const pugi::xml_document alone = Parse(Format("<source>{}</source>", patch).c_str());

            String error;
            EXPECT_FALSE(CheckNodePatches(mixed.document_element(), error)) << patch;
            EXPECT_TRUE(Mentions(error, "patch-")) << patch << ": " << error.c_str();

            Vector<String> warnings;
            ApplyNodePatches(canvas.document_element(), alone.document_element(), warnings);
            EXPECT_EQ(warnings.size(), 1u) << patch;
            EXPECT_EQ(TextOf(canvas), before) << patch;
        }
    }

}  // namespace BECore::Tests
