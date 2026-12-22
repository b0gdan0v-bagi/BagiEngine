// `content_validate` and the references it walks, over content of a temporary root.

#include <BECore/ContentValidateFixture.h>
#include <BECore/ContentValidateTypes.h>
#include <BECore/Reflection/IPropertyVisitor.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Widgets/ContentReferences.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <Generated/ContentValidateTypes.gen.hpp>

namespace BECore::Tests {

    namespace {

        class ContentValidateTest : public ContentValidateFixture {};

        constexpr StringView kCleanNodes = R"(
<node name="Hero"><components>
  <component type="SpriteRendererComponent" spriteId="ok" texturePath="assets/never_read.png"/>
  <component type="AudioSourceComponent" clip="assets/ok.wav"/>
  <component type="TextComponent" fontPath="assets/ok.ttf"/>
</components></node>
<node name="Hud"><components>
  <component type="UICanvasComponent" source="assets/ui/ok.ui.xml"><elements>
    <element type="UIElement" name="Icon"><components><component type="UIImageComponent" sprite="ok"/></components></element>
    <element type="UIListView" name="Rows" bind="rows"><children><element type="UIElement" height="40"><components><component type="UIImageComponent" sprite="{.icon}"/></components></element></children></element>
  </elements></component>
</components></node>
<node ref="nodes/Box"/>
)";

        constexpr StringView kBrokenNodes = R"(
<node name="Hero"><components>
  <component type="SpriteRendererComponent" spriteId="ghost"/>
  <component type="AudioSourceComponent" clip="assets/no.wav"/>
  <component type="TextComponent" fontPath="assets/no.ttf"/>
</components><children>
  <node name="Shadow"><components><component type="SpriteRendererComponent" texturePath="assets/no.png"/></components></node>
  <node name="Trophy"><components><component type="SpriteRendererComponent" spriteId="lost"/></components></node>
</children></node>
<node name="Hud"><components>
  <component type="UICanvasComponent" source="assets/ui/no.ui.xml"><elements>
    <element type="UIElement" name="Bar"><children>
      <element type="UIPanel" name="Icon" sprite="ghost"/>
    </children><components><component type="UIImageComponent" sprite="ghost"/></components></element>
  </elements></component>
</components></node>
)";

    }  // namespace

    TEST_F(ContentValidateTest, ACleanSceneIsOkWithNoFindings) {
        WriteNodeFile("Box", R"(<component type="TransformComponent"/>)");
        ASSERT_NO_FATAL_FAILURE(Start(kCleanNodes));

        const ControlReply reply = Call();

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(String(reply.Result().Raw()), R"({"checked":1,"document":"scene:Main","errors":0,"findings":[],"ok":true,"truncated":false,"warnings":0})");
    }

    TEST_F(ContentValidateTest, BrokenReferencesNameTheNodeTheComponentAndTheField) {
        ASSERT_NO_FATAL_FAILURE(Start(kBrokenNodes));

        const ContentValidateAnswer answer = Validate();

        Vector<String> expected{
            "Error Reference Hero|SpriteRendererComponent|spriteId",
            "Error Reference Hero|AudioSourceComponent|clip",
            "Error Reference Hero|TextComponent|fontPath",
            "Error Reference Hero/Shadow|SpriteRendererComponent|texturePath",
            "Error Reference Hero/Trophy|SpriteRendererComponent|spriteId",
            "Error Reference Hud|UICanvasComponent|source",
            "Error Reference Hud|UICanvasComponent|elements[0].children[0].sprite",
            "Error Reference Hud|UICanvasComponent|elements[0].components[0].sprite",
        };
        Vector<String> found = BriefsOf(answer);
        eastl::sort(found.begin(), found.end());
        eastl::sort(expected.begin(), expected.end());
        EXPECT_EQ(found, expected);
        EXPECT_EQ(answer.errors, expected.size());
        EXPECT_FALSE(answer.ok);
        EXPECT_NE(MessageOf(answer, "Error Reference Hero/Trophy|SpriteRendererComponent|spriteId").find("assets/lost.png"), String::npos);
        SceneNode& hero = Require(FindNodeBelow(_active->GetRootNode(), "Hero"));
        for (const ContentFinding& finding : answer.findings) {
            if (finding.node == "Hero") {
                EXPECT_EQ(finding.id, hero.GetRuntimeId());
            }
        }
    }

    TEST_F(ContentValidateTest, TheScreenOfACanvasIsReadAndItsFindingsStandAtTheSource) {
        Write("assets/ui/bad.ui.xml", R"(<screen><elements>
  <element type="UIElement" name="Logo"><components><component type="UIImageComponent" sprite="ghost"/></components></element>
  <element type="UINothing" name="Gone"/>
</elements></screen>)");
        Write("assets/ui/page.ui.html", "<html></html>");
        ASSERT_NO_FATAL_FAILURE(Start(R"(
<node name="Hud"><components><component type="UICanvasComponent" source="assets/ui/bad.ui.xml"/></components></node>
<node name="Web"><components><component type="UICanvasComponent" source="assets/ui/page.ui.html"/></components></node>
)"));

        const ContentValidateAnswer answer = Validate();

        EXPECT_EQ(BriefsOf(answer), (Vector<String>{"Error Read Hud|UICanvasComponent|source", "Error Reference Hud|UICanvasComponent|source"}));
        EXPECT_NE(MessageOf(answer, "Error Read Hud|UICanvasComponent|source").find("assets/ui/bad.ui.xml: line 3:"), String::npos);
        EXPECT_NE(MessageOf(answer, "Error Reference Hud|UICanvasComponent|source").find("elements[0].components[0].sprite"), String::npos);
    }

    TEST_F(ContentValidateTest, AnInstanceWhoseNodeFileNoLongerLoadsIsFound) {
        WriteNodeFile("Box", R"(<component type="TransformComponent"/>)");
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node ref="nodes/Box"/>)"));
        Write("config/nodes/Box.xml", "<node name=");

        const ContentValidateAnswer answer = Validate();

        // The file as it is now: a load drops the reference, a save can only write the live instance inline
        EXPECT_EQ(BriefsOf(answer), (Vector<String>{"Error Dropped ||", "Warning SaveNote Box||", "Error Reference Box||sourceRef"}));
    }

    TEST_F(ContentValidateTest, GeneratedNodesAndWhatIsBelowThemAreNotChecked) {
        ASSERT_NO_FATAL_FAILURE(Start(""));
        const IntrusivePtr<SceneNode> made = _active->CreateNode("Made"_intern);
        const IntrusivePtr<SceneNode> below = _active->CreateNode("Below"_intern, made.Get());
        below->SetGenerated(false);
        for (SceneNode* node : {made.Get(), below.Get()}) {
            auto sprite = New<SpriteRendererComponent>();
            sprite->_spriteId = "ghost"_intern;
            node->AddComponent(sprite);
        }

        // What a save cannot keep is said, what the nodes hold is not looked at
        EXPECT_EQ(BriefsOf(Validate()), Vector<String>{"Error SaveNote Made/Below||"});
    }

    TEST_F(ContentValidateTest, WithoutAConfigManagerTheFilesAreOneUncheckedWarning) {
        ASSERT_NO_FATAL_FAILURE(Start(kBrokenNodes));
        _provided = nullptr;

        const ContentValidateAnswer answer = Validate();

        const Vector<String> found = BriefsOf(answer);
        EXPECT_EQ(eastl::count(found.begin(), found.end(), String("Warning Unchecked ||")), 1);
        // The sprite names are still checked: they need the library alone
        EXPECT_EQ(answer.errors, 3u) << testing::PrintToString(found);
    }

    TEST_F(ContentValidateTest, ARequestWithoutASceneOrWithAParamIsRefused) {
        ASSERT_NO_FATAL_FAILURE(Start(""));
        EXPECT_EQ(Call(R"({"nothing":1})").ErrorCode(), "invalid_params");
        _active = nullptr;
        EXPECT_EQ(Call().ErrorCode(), "no_scene");
    }

    TEST(ContentFindingsTest, WhatIsPastTheLimitIsCountedAndNotKept) {
        ContentFindings findings;
        constexpr size_t kPast = 3;
        for (size_t i = 0; i < ContentFindingLimits::kMaxFindings + kPast; ++i) {
            findings.AddUnchecked("one more");
        }
        EXPECT_TRUE(findings.IsTruncated());
        EXPECT_EQ(findings.GetWarningCount(), ContentFindingLimits::kMaxFindings + kPast);
        EXPECT_EQ(findings.TakeKept().size(), ContentFindingLimits::kMaxFindings);
    }

    TEST_F(ContentValidateTest, TheReferenceWalkReachesListsOptionalsAndHiddenFields) {
        ASSERT_NO_FATAL_FAILURE(Start(""));
        ContentProbe probe;
        probe.parts.push_back().texture = "assets/ok.png";
        probe.parts.push_back().texture = "assets/no.png";
        probe.spare.emplace().texture = "assets/gone.png";
        probe.secret = "ghost"_intern;

        Vector<String> fields;
        FindBrokenReferences([&probe](IPropertyVisitor& visitor) { probe.AcceptPropertyVisitor(visitor); }, {&_fileSystem, &_library},
                             [&fields](StringView field, StringView) { fields.push_back(String(field)); });

        EXPECT_EQ(fields, (Vector<String>{"parts[1].texture", "spare.texture", "secret"}));
    }

    TEST_F(ContentValidateTest, ANodeOrAConfigIsThereInEitherOfItsSpellings) {
        WriteNodeFile("Box", "");
        Write("config/Cooked.bin", "cooked");
        ASSERT_NO_FATAL_FAILURE(Start(""));

        // The reflection generator takes neither kind on a field, so the attributes are handed over as a visit of its own would
        const auto isBroken = [this](AssetKind kind, PoolString value) {
            bool broken = false;
            FindBrokenReferences(
                [kind, &value](IPropertyVisitor& visitor) {
                    FieldAttributes attributes;
                    attributes.asset = kind;
                    visitor.BeginField(attributes);
                    visitor.Visit("file", value);
                    visitor.EndField();
                },
                {&_fileSystem, &_library}, [&broken](StringView, StringView) { broken = true; });
            return broken;
        };

        EXPECT_FALSE(isBroken(AssetKind::Node, "nodes/Box"_intern));
        EXPECT_FALSE(isBroken(AssetKind::Node, "config/nodes/Box.xml"_intern));
        EXPECT_TRUE(isBroken(AssetKind::Node, "nodes/Missing"_intern));
        EXPECT_FALSE(isBroken(AssetKind::Config, "config/Cooked.xml"_intern));
        EXPECT_TRUE(isBroken(AssetKind::Config, "config/Missing.xml"_intern));
    }

}  // namespace BECore::Tests
