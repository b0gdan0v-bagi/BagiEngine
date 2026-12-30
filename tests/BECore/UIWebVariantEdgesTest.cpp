// `@media` and state rules of HTML + CSS that move an element between the placements of a rect: the edge anchors, the pivot and the margin of the variants

#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/UI/UICanvasLayout.h>
#include <BECore/UI/UIScreenContent.h>
#include <BECore/UI/UIWebCompiler.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kLong = 1280.0f;
        constexpr float kShort = 720.0f;

        /// One compiled screen on a canvas whose unit is a pixel in both orientations
        struct Screen {
            String xml;
            UIWebReport report;
            UIScreenContent content;
            UICanvasLayout layout;
            UILayoutContext context;

            [[nodiscard]] UIElement& Element(const char* name) const {
                return Require(layout.root->FindByName(PoolString::Intern(name)));
            }

            void Update() {
                layout.Update(context);
            }

            void Landscape() {
                context.outputWidth = kLong;
                context.outputHeight = kShort;
                Update();
            }

            void Portrait() {
                context.outputWidth = kShort;
                context.outputHeight = kLong;
                Update();
            }

            void SetState(const char* element, const char* state, bool on) {
                Element(element).SetState(PoolString::Intern(state), on);
                layout.Invalidate();
                Update();
            }
        };

        UniquePtr<Screen> Compile(const char* html, const char* css) {
            auto screen = MakeUnique<Screen>();
            screen->xml = UIWebCompiler::Compile(Format("<style>{}</style>{}", css, html), {}, screen->report);
            XmlDeserializer deserializer;
            EXPECT_TRUE(deserializer.LoadFromString(screen->xml)) << screen->xml.c_str();
            screen->content.Deserialize(deserializer);
            EXPECT_FALSE(deserializer.HasErrors()) << screen->xml.c_str();
            screen->layout.root->children = screen->content.elements;
            screen->layout.variants = screen->content.variants;
            return screen;
        }

        void ExpectRect(const Screen& screen, const char* name, const Rect& expected) {
            const Rect actual = screen.Element(name).rect;
            EXPECT_FLOAT_EQ(actual.x, expected.x) << screen.xml.c_str();
            EXPECT_FLOAT_EQ(actual.y, expected.y) << screen.xml.c_str();
            EXPECT_FLOAT_EQ(actual.w, expected.w) << screen.xml.c_str();
            EXPECT_FLOAT_EQ(actual.h, expected.h) << screen.xml.c_str();
        }

        String FirstIssue(const Screen& screen) {
            return screen.report.issues.empty() ? String() : screen.report.issues.front().message;
        }

        class UIWebVariantEdgesTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }
        };

        constexpr const char* kOne = R"(<div id="e"></div>)";

    }  // namespace

    TEST_F(UIWebVariantEdgesTest, AMediaBlockTurnsAStretchedAxisIntoASizedOneAndTheBaseComesBack) {
        const auto screen = Compile(kOne, "#e { left: 10px; right: 30px; top: 20px; height: 40px } @media (orientation: portrait) { #e { right: auto; width: 100px } }");
        ASSERT_FALSE(screen->report.HasIssues()) << FirstIssue(*screen).c_str();

        screen->Landscape();
        ExpectRect(*screen, "e", {10.0f, 20.0f, kLong - 40.0f, 40.0f});
        screen->Portrait();
        ExpectRect(*screen, "e", {10.0f, 20.0f, 100.0f, 40.0f});
        screen->Landscape();
        ExpectRect(*screen, "e", {10.0f, 20.0f, kLong - 40.0f, 40.0f});
    }

    TEST_F(UIWebVariantEdgesTest, AMediaBlockStretchesASizedAxisAndWritesNoSizeForIt) {
        const auto screen = Compile(kOne, "#e { left: 10px; width: 100px; height: 20px } @media (orientation: portrait) { #e { right: 30px; width: auto } }");
        ASSERT_FALSE(screen->report.HasIssues()) << FirstIssue(*screen).c_str();
        EXPECT_EQ(screen->xml.find("width=\"0\""), String::npos) << screen->xml.c_str();

        screen->Landscape();
        ExpectRect(*screen, "e", {10.0f, 0.0f, 100.0f, 20.0f});
        screen->Portrait();
        ExpectRect(*screen, "e", {10.0f, 0.0f, kShort - 40.0f, 20.0f});
        screen->Landscape();
        ExpectRect(*screen, "e", {10.0f, 0.0f, 100.0f, 20.0f});
    }

    TEST_F(UIWebVariantEdgesTest, AMediaBlockChangesTheInsetsAndTheMarginOfAStretchedElement) {
        const auto screen = Compile(R"(<div id="e"></div><div id="m"></div>)", "#e { left: 10px; right: 30px; top: 0; bottom: 0 } #m { inset: 0; margin: 8px }"
                                                                               "@media (orientation: portrait) { #e { left: 50px; top: 5px } #m { margin: 0 } }");
        ASSERT_FALSE(screen->report.HasIssues()) << FirstIssue(*screen).c_str();

        screen->Portrait();
        ExpectRect(*screen, "e", {50.0f, 5.0f, kShort - 80.0f, kLong - 5.0f});
        ExpectRect(*screen, "m", {0.0f, 0.0f, kShort, kLong});
        screen->Landscape();
        ExpectRect(*screen, "e", {10.0f, 0.0f, kLong - 40.0f, kShort});
        ExpectRect(*screen, "m", {8.0f, 8.0f, kLong - 16.0f, kShort - 16.0f});
    }

    TEST_F(UIWebVariantEdgesTest, AStateTurnsAStretchedAxisIntoASizedOneAndBack) {
        const auto screen = Compile(R"(<div id="e" data-state="narrow"></div>)", "#e { left: 10px; right: 30px; height: 40px } #e.narrow { right: auto; width: 100px }");
        ASSERT_FALSE(screen->report.HasIssues()) << FirstIssue(*screen).c_str();
        screen->Landscape();

        screen->SetState("e", "narrow", true);
        ExpectRect(*screen, "e", {10.0f, 0.0f, 100.0f, 40.0f});
        screen->SetState("e", "narrow", false);
        ExpectRect(*screen, "e", {10.0f, 0.0f, kLong - 40.0f, 40.0f});
    }

    TEST_F(UIWebVariantEdgesTest, AStateThatChangesTheAnchorIsNotMaskedByTheEdgesOfAnEarlierVariant) {
        const auto screen = Compile(R"(<div id="e" data-state="full"></div>)", "#e { width: 100px; height: 20px }"
                                                                               "@media (orientation: portrait) { #e { left: 10px; right: 30px; width: auto } #e.full { anchor: stretch } }");
        ASSERT_FALSE(screen->report.HasIssues()) << FirstIssue(*screen).c_str();
        screen->Portrait();
        ExpectRect(*screen, "e", {10.0f, 0.0f, kShort - 40.0f, 20.0f});

        screen->SetState("e", "full", true);
        ExpectRect(*screen, "e", {10.0f, 0.0f, kShort - 40.0f, kLong});
    }

    TEST_F(UIWebVariantEdgesTest, AStateTurnsTheEdgesOfAnElementThatIsStillShowing) {
        const auto screen = Compile(R"(<div id="e" data-state="wide"></div>)",
                                    "#e { left: 10px; top: 10px; width: 100px; height: 20px; background: #000000; transition: opacity 1s } #e.wide { right: 30px; width: auto }");
        ASSERT_FALSE(screen->report.HasIssues()) << FirstIssue(*screen).c_str();
        screen->Element("e").style.visible = false;
        screen->Landscape();
        screen->Element("e").style.visible = true;
        screen->layout.time = 10.0;
        screen->layout.Invalidate();
        screen->Update();
        ASSERT_TRUE(screen->layout.IsTransitioning(10.25));

        screen->layout.time = 10.25;
        screen->SetState("e", "wide", true);
        ExpectRect(*screen, "e", {10.0f, 10.0f, kLong - 40.0f, 20.0f});

        screen->layout.time = 12.0;
        EXPECT_TRUE(screen->layout.AdvanceTransitions(12.0));
        screen->Update();
        EXPECT_FALSE(screen->layout.IsTransitioning(12.0));
        ExpectRect(*screen, "e", {10.0f, 10.0f, kLong - 40.0f, 20.0f});
    }

    TEST_F(UIWebVariantEdgesTest, TheChildOfAStackKeepsTheSizeItIsGiven) {
        const auto screen = Compile(R"(<div id="row"><div id="c"></div></div>)", "#row { display: flex; width: 300px; height: 100px } #c { width: 100px; height: 20px }"
                                                                                 "@media (orientation: portrait) { #c { left: 0; right: 0; width: auto } }");
        ASSERT_EQ(screen->content.variants.size(), 1u) << screen->xml.c_str();
        screen->Portrait();
        EXPECT_FLOAT_EQ(screen->Element("c").rect.w, 0.0f) << "the stack reads the width, so `auto` has to be written over the base one";
    }

}  // namespace BECore::Tests
