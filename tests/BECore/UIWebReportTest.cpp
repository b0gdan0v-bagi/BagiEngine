#include <BECore/UI/UICssParser.h>
#include <BECore/UI/UIWebCompiler.h>
#include <Common/EngineEnvironment.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// The XML and the report of one compile
        struct Compiled {
            String xml;
            UIWebReport report;

            [[nodiscard]] size_t IssuesMentioning(const char* text) const {
                size_t count = 0;
                for (const UIWebIssue& issue : report.issues) {
                    if (issue.message.find(text) != String::npos) {
                        ++count;
                    }
                }
                return count;
            }
        };

        UniquePtr<Compiled> Compile(const String& html, const String& css = {}) {
            auto compiled = MakeUnique<Compiled>();
            const String source = css.empty() ? html : Format("<style>{}</style>{}", css, html);
            compiled->xml = UIWebCompiler::Compile(source, {}, compiled->report);
            return compiled;
        }

    }  // namespace

    class UIWebReportTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_F(UIWebReportTest, ADeclarationThatIsNotReadIsReportedWithItsLine) {
        for (const char* declaration : {"color red", "color: ", ": red", "color: !important"}) {
            const auto sheet = Compile(R"(<div id="d"></div>)", Format("\n#d {{\n {}; }}", declaration));
            ASSERT_EQ(sheet->report.issues.size(), 1u) << declaration;
            EXPECT_EQ(sheet->report.issues[0].line, 3u) << declaration;
            EXPECT_EQ(sheet->report.declarations, 0u) << declaration;
            EXPECT_FALSE(sheet->report.broken) << declaration;

            const auto attribute = Compile(Format("\n<div id=\"d\" style=\"{}\"></div>", declaration));
            ASSERT_EQ(attribute->report.issues.size(), 1u) << declaration;
            EXPECT_EQ(attribute->report.issues[0].line, 2u) << declaration;
        }
    }

    TEST_F(UIWebReportTest, ASheetThatIsNotClosedIsBroken) {
        for (const char* css : {"#d { color: red }\n/* half", "#d { color: red }\n#d { color: blue", "\n@media (orientation: portrait) { #d { color: red }"}) {
            const auto compiled = Compile(R"(<div id="d">text</div>)", css);
            ASSERT_EQ(compiled->report.issues.size(), 1u) << css;
            EXPECT_EQ(compiled->report.issues[0].line, 2u) << css;
            EXPECT_TRUE(compiled->report.broken) << css;
        }
        const auto attribute = Compile(R"(<div id="d" style="color: red; /* half">text</div>)");
        EXPECT_EQ(attribute->IssuesMentioning("never closed"), 1u);
        EXPECT_FALSE(attribute->report.broken);
    }

    TEST_F(UIWebReportTest, ASheetCutByALimitIsBroken) {
        String css;
        for (size_t i = 0; i <= UICssParser::kMaxRules; ++i) {
            css += "div { color: red }\n";
        }
        const auto compiled = Compile(R"(<div id="d">text</div>)", css);
        EXPECT_EQ(compiled->report.issues.size(), 1u);
        EXPECT_TRUE(compiled->report.broken);
    }

    TEST_F(UIWebReportTest, CommentsAndStraySemicolonsAreQuiet) {
        const auto compiled = Compile(R"(<div id="d" style="; color: red;; /* last */">text</div>)", "/* head */ #d { ; /* one */ ; font-size: 20px;; /* two */ } /* tail */");
        EXPECT_FALSE(compiled->report.HasIssues()) << compiled->report.issues[0].message.c_str();
        EXPECT_FALSE(compiled->report.broken);
    }

}  // namespace BECore::Tests
