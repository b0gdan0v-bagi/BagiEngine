// What `content_validate` says when the form a save writes does not load as the live scene, and what the cook of that form finds.

#include <BECore/Config/XmlDocument.h>
#include <BECore/ContentValidateFixture.h>
#include <BECore/ContentValidateTypes.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/Scene/SceneDetachedRead.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneRoundTrip.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIElement.h>
#include <BECore/Widgets/ContentFindings.h>
#include <Common/LogRecorder.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

namespace BECore::Tests {

    namespace {

        class ContentValidateRoundTripTest : public ContentValidateFixture {
        protected:
            void TearDown() override {
                ContentLosingComponent::isLossy = false;
                ContentValidateFixture::TearDown();
            }

            /// Every file below the content root with its bytes, in the order of the paths
            Vector<Pair<String, String>> ContentFilesNow() const {
                Vector<Pair<String, String>> files;
                const auto walked = WalkDirectory(Root(), WalkMode::Tree, [&](StringView relative, FileKind kind) {
                    if (kind == FileKind::File) {
                        files.emplace_back(String(relative), ReadFile(Root() / relative));
                    }
                    return true;
                });
                EXPECT_TRUE(walked.has_value());
                eastl::sort(files.begin(), files.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
                return files;
            }

            /// The findings of the comparison of the live scene with @p savedScene, a `<scene>` element as text
            ContentFindings Compare(StringView savedScene, const Vector<SceneReadError>& reported = {}) {
                XmlDocument saved;
                EXPECT_TRUE(saved.LoadFromString(savedScene));
                ContentFindings findings;
                CheckSceneRoundTrip(*_active, saved.GetRoot().GetPugiNode(), MakeFileSystemNodeLoader(_fileSystem), DiagnosticsMode::Warn, reported, findings);
                return findings;
            }

            static Vector<String> BriefsOfKept(const ContentFindings& findings) {
                Vector<String> briefs;
                for (const ContentFinding& finding : findings.GetKept()) {
                    briefs.push_back(Brief(finding));
                }
                return briefs;
            }
        };

        constexpr StringView kMixedNodes = R"(
<node ref="nodes/Box" name="Moved" layer="3"><components><component type="TransformComponent" x="40.5"/></components></node>
<node ref="nodes/Box" name="Grown"/>
<node name="Hero"><components>
  <component type="SpriteRendererComponent" spriteId="ok" texturePath="assets/never_read.png" enabled="false"/>
  <component type="TextComponent" text="  two&#10;lines  " fontPath="assets/ok.ttf" fontSize="17.3"/>
</components><children><node name="Twin"/><node name="Twin" layer="-2"/></children></node>
<node name="Hud"><components>
  <component type="UICanvasComponent" source="assets/ui/ok.ui.xml"><elements>
    <element type="UIElement" name="Icon"><components><component type="UIImageComponent" sprite="ok"/></components></element>
  </elements></component>
</components></node>
)";

    }  // namespace

    TEST_F(ContentValidateRoundTripTest, ASceneThatASaveKeepsHasNoFindingOfTheRoundTripOrTheCookAndNoFileChanges) {
        WriteNodeFile("Box", R"(<component type="TransformComponent"/><component type="QuadRendererComponent"/>)");
        ASSERT_NO_FATAL_FAILURE(Start(kMixedNodes, R"(viewWidth="640" viewHeight="360")"));
        // An authored child, which the save writes as a patch of the reference
        Require(FindNodeBelow(_active->GetRootNode(), "Grown")).AddChild("Added"_intern)->SetGenerated(false);
        _active->CreateNode("Spawned"_intern);
        const auto before = ContentFilesNow();

        const ContentValidateAnswer answer = Validate(R"({"cook":true})");

        EXPECT_EQ(BriefsOf(answer), Vector<String>{});
        EXPECT_EQ(ContentFilesNow(), before);
    }

    TEST_F(ContentValidateRoundTripTest, AFieldThatALoadOfTheSaveLosesIsNamed) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(
<node name="Hero"><components><component type="ContentLosingComponent" kept="1" lost="5"/></components>
<children><node name="Deep"><components><component type="ContentLosingComponent" lost="7"/></components></node></children></node>
)"));
        ContentLosingComponent::isLossy = true;

        const ContentValidateAnswer answer = Validate();

        // The writer finds too that its patched element does not load as the scene, and writes it whole
        ASSERT_EQ(BriefsOf(answer), (Vector<String>{"Warning SaveNote ||", "Error RoundTrip Hero|ContentLosingComponent|lost", "Error RoundTrip Hero/Deep|ContentLosingComponent|lost"}));
        EXPECT_EQ(answer.findings[2].id, Require(FindNodeBelow(_active->GetRootNode(), "Deep")).GetRuntimeId());
        EXPECT_EQ(answer.findings[1].message, "the scene has 5, the saved form reads back as 0");
        EXPECT_FALSE(answer.ok);
    }

    TEST_F(ContentValidateRoundTripTest, EveryDifferenceIsNamedAtTheDeepestPlaceThatHasIt) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(
<node name="A"><components><component type="TransformComponent" x="1"/><component type="QuadRendererComponent"/></components>
<children><node name="Kid"/></children></node>
<node name="Hud"><components><component type="UICanvasComponent"><elements>
  <element type="UIElement" name="One" width="80" height="80"/><element type="UIElement" name="Two" width="80" height="80"/>
</elements></component></components></node>
<node name="Gone"/>
<node name="Same"><components><component type="UICanvasComponent"><elements><element type="UIElement" name="Panel" width="80"/></elements></component></components></node>
)"));

        const ContentFindings findings = Compare(R"(<scene type="Scene" name="Main" viewWidth="10"><nodes>
<node name="A" layer="2"><components><component type="TransformComponent" x="2"/></components><children><node name="Kid"/><node name="New"/></children></node>
<node name="Hud"><components><component type="UICanvasComponent"><elements><element type="UIElement" name="Two" width="80" height="80"/></elements></component></components></node>
<node name="Same"><components><component type="UICanvasComponent"><elements><element type="UIElement" name="Panel" width="90"/></elements></component></components></node>
</nodes></scene>)");

        EXPECT_EQ(BriefsOfKept(findings), (Vector<String>{"Error RoundTrip ||viewWidth", "Error RoundTrip A||layer", "Error RoundTrip A|TransformComponent|x",
                                                          "Error RoundTrip A|QuadRendererComponent|", "Error RoundTrip A/New||", "Error RoundTrip Hud|UICanvasComponent|elements[0]",
                                                          "Error RoundTrip Gone||", "Error RoundTrip Same|UICanvasComponent|elements[0].width"}));
    }

    TEST_F(ContentValidateRoundTripTest, AReadErrorOfTheSavedFormIsAFindingUnlessTheCheckOfTheFileNamedIt) {
        constexpr StringView kNodes = R"(<node name="Hero"><components><component type="ContentValidateNoSuchComponent"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Start(kNodes));
        const String saved = Format(R"(<scene type="Scene" name="Main"><nodes>{}</nodes></scene>)", kNodes);
        XmlDocument document;
        ASSERT_TRUE(document.LoadFromString(StringView(saved)));
        const Vector<DetachedNode> read = ReadSceneNodesDetached(document.GetRoot().GetPugiNode(), MakeFileSystemNodeLoader(_fileSystem), DiagnosticsMode::Warn, "test");
        ASSERT_EQ(read.size(), 1u);
        ASSERT_EQ(read.front().errors.size(), 1u);

        EXPECT_EQ(BriefsOfKept(Compare(StringView(saved))), Vector<String>{"Error RoundTrip Hero||"});
        EXPECT_EQ(BriefsOfKept(Compare(StringView(saved), {{"Hero", read.front().errors.front()}})), Vector<String>{});
    }

    TEST_F(ContentValidateRoundTripTest, AnErrorThatTheSaveKeepsInTheFileIsReportedOnce) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node name="Hero" type="ContentValidateNoSuchNode"/>)"));

        EXPECT_EQ(BriefsOf(Validate()), Vector<String>{"Error Read Hero||"});
    }

    TEST_F(ContentValidateRoundTripTest, ASaveOfAMisspelledNodeElementWritesTheSceneWhole) {
        // A load makes a node of it, which an edit of the `<node>` elements alone would write a second time
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node name="Hero"/><nod name="Stray"/>)"));

        EXPECT_EQ(BriefsOf(Validate()), Vector<String>{"Warning SaveNote ||"});
    }

    TEST_F(ContentValidateRoundTripTest, TheDryRunOfTheSaveLogsNothingAsASave) {
        // An element of the file that a load reads with an error
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node name="Hero" type="ContentValidateNoSuchNode"/>)"));
        LogRecorder log;

        Validate();
        LogEvent::Flush();

        for (const LogLevel level : {LogLevel::Warning, LogLevel::Error}) {
            EXPECT_EQ(log.Messages(level, {"Scene save:"}), Vector<String>{});
        }
        EXPECT_NE(log.Find(LogLevel::Error, {"Content check: scene 'Main'", "ContentValidateNoSuchNode"}), nullptr);
    }

    TEST_F(ContentValidateRoundTripTest, ACanvasNestedDeeperThanAFileCanBeIsAnErrorOfTheSavedForm) {
        ASSERT_NO_FATAL_FAILURE(
            Start(R"(<node name="Hud"><components><component type="UICanvasComponent"><elements><element type="UIElement" name="Top"/></elements></component></components></node>)"));
        const IntrusivePtr<UICanvasComponent> canvas = Require(FindNodeBelow(_active->GetRootNode(), "Hud")).GetComponent<UICanvasComponent>();
        UIElement* deepest = canvas->_elements.front().Get();
        for (size_t level = 0; level < JsonWriter::kMaxDepth; ++level) {
            const IntrusivePtr<UIElement> child = New<UIElement>();
            deepest->children.push_back(child);
            deepest = child.Get();
        }

        const ContentValidateAnswer answer = Validate();

        EXPECT_NE(eastl::find_if(answer.findings.begin(), answer.findings.end(),
                                 [](const ContentFinding& finding) { return finding.severity == ContentSeverity::Error && finding.message.find("nested deeper than") != String::npos; }),
                  answer.findings.end());
    }

    TEST_F(ContentValidateRoundTripTest, TheCookOfTheSavedFormIsAskedFor) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node name="Hero"><components><component type="TransformComponent" contentValidateNoSuchKey="1"/></components></node>)", R"(contentValidateSceneKey="1")"));
        const Vector<String> read{"Warning Read ||", "Warning Read Hero||"};

        EXPECT_EQ(BriefsOf(Validate()), read);
        EXPECT_EQ(BriefsOf(Validate(R"({"cook":false})")), read);

        const ContentValidateAnswer cooked = Validate(R"({"cook":true})");

        ASSERT_EQ(BriefsOf(cooked), (Vector<String>{"Warning Read ||", "Warning Read Hero||", "Error Cook ||", "Error Cook Hero||"}));
        EXPECT_NE(cooked.findings[2].message.find("contentValidateSceneKey"), String::npos) << cooked.findings[2].message.c_str();
        EXPECT_NE(cooked.findings[3].message.find("contentValidateNoSuchKey"), String::npos) << cooked.findings[3].message.c_str();
        EXPECT_FALSE(cooked.ok);
    }

    TEST_F(ContentValidateRoundTripTest, AnyParamButABooleanOrNullCookIsRefused) {
        ASSERT_NO_FATAL_FAILURE(Start(""));

        for (const StringView params : {R"({"cook":1})", R"({"cok":true})", R"({"cook":true,"other":1})"}) {
            const ControlReply reply = Call(params);
            EXPECT_EQ(reply.ErrorCode(), ControlErrors::kInvalidParams) << String(params).c_str();
        }

        // A null member is one left out
        const ControlReply left = Call(R"({"cook":null})");
        ASSERT_TRUE(left.IsOk()) << String(left.ErrorCode()).c_str();
        EXPECT_EQ(BriefsOf(Validate(R"({"cook":null})")), BriefsOf(Validate()));
    }

}  // namespace BECore::Tests
