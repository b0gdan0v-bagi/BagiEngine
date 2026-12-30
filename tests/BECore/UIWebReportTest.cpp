#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/UI/UICssParser.h>
#include <BECore/UI/UILayout.h>
#include <BECore/UI/UIScreenContent.h>
#include <BECore/UI/UIWebCompiler.h>
#include <Common/EngineEnvironment.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// The XML and the report of one compile
        struct Compiled {
            String xml;
            UIWebReport report;

            /// An attribute of the element of that name; "" when there is none
            [[nodiscard]] String Attr(const char* name, const char* attribute) const {
                pugi::xml_document document;
                EXPECT_TRUE(document.load_string(xml.c_str()));
                return document.find_node([name](pugi::xml_node node) { return String(node.attribute("name").as_string()) == name; }).attribute(attribute).as_string();
            }

            /// The rect of an element of a screen of 1280 x 720 units
            [[nodiscard]] Rect RectOf(const char* name) const {
                XmlDeserializer deserializer;
                EXPECT_TRUE(deserializer.LoadFromString(xml));
                UIScreenContent content;
                content.Deserialize(deserializer);
                for (const auto& element : content.elements) {
                    if (const UIElement* found = element->FindByName(PoolString::Intern(name))) {
                        return UILayout::ResolveRect({0.0f, 0.0f, 1280.0f, 720.0f}, found->style.rect);
                    }
                }
                ADD_FAILURE() << "no element " << name;
                return {};
            }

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

    TEST_F(UIWebReportTest, ALineOfAStyleElementIsCountedFromTheTopOfTheDocument) {
        const auto compiled = Compile("\n\n<style>\n\n#d { color red; }</style><div id=\"d\"></div>");
        ASSERT_EQ(compiled->report.issues.size(), 1u);
        EXPECT_EQ(compiled->report.issues[0].line, 5u);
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

    TEST_F(UIWebReportTest, APictureNothingDrawsIsReported) {
        for (const char* html : {R"(<button id="e">Go</button>)", R"(<div id="e">text</div>)", R"(<img id="e" src="Coin">)", R"(<div id="e" data-widget="segmented" data-bind="v"></div>)",
                                 R"(<div id="e" data-widget="toggle" data-bind="v">On</div>)", R"(<div id="e" data-widget="slider" data-bind="v"></div>)",
                                 R"(<div id="e" data-widget="progress" data-bind="v"></div>)", R"(<input id="e">)"}) {
            for (const char* declaration : {"background-image: url(Panel9)", "border-image-slice: 8"}) {
                const auto compiled = Compile(html, Format("#e {{ display: flex; {} }}", declaration));
                const String property(declaration, StringView(declaration).find(':'));
                EXPECT_EQ(compiled->IssuesMentioning(Format("{} is not drawn", property).c_str()), 1u) << html << declaration;
            }
        }
        EXPECT_FALSE(Compile(R"(<div id="e"></div>)", "#e { background-image: url(Panel9); border-image-slice: 8 }")->report.HasIssues());
        for (const char* css : {"button:hover { background-image: url(Panel9) }", "@media (orientation: portrait) { button { background-image: url(Panel9) } }"}) {
            EXPECT_EQ(Compile(R"(<button id="e">Go</button>)", css)->IssuesMentioning("background-image is not drawn"), 1u) << css;
        }
    }

    TEST_F(UIWebReportTest, AStateThatTakesSomethingAwayIsReported) {
        constexpr const char* kButton = R"(<button id="b">Go</button>)";
        EXPECT_EQ(Compile(kButton, "button { background: #333 } button:hover { background: transparent }")->IssuesMentioning("transparent fill"), 1u);
        EXPECT_EQ(Compile(kButton, "button { box-shadow: 0 2px 4px black } button:active { box-shadow: none }")->IssuesMentioning("'shadow'"), 1u);
        EXPECT_EQ(Compile(kButton, "button { opacity: 0.5 } button:hover { opacity: 1 }")->IssuesMentioning("'opacity'"), 1u);
        const auto solid = Compile(kButton, "button { background: linear-gradient(#111, #222) } button:hover { background: #333 }");
        EXPECT_FALSE(solid->report.HasIssues()) << solid->report.issues[0].message.c_str();
    }

    TEST_F(UIWebReportTest, TwoOppositeSidesStretchOneAxis) {
        const auto stretched = Compile(R"(<div id="e"></div>)", "#e { left: 10px; right: 30px; top: 20px; height: 40px; margin: 0 1px }");
        EXPECT_FALSE(stretched->report.HasIssues()) << stretched->report.issues[0].message.c_str();
        const Rect wide = stretched->RectOf("e");
        EXPECT_FLOAT_EQ(wide.x, 11.0f);
        EXPECT_FLOAT_EQ(wide.w, 1280.0f - 10.0f - 30.0f - 2.0f);
        EXPECT_FLOAT_EQ(wide.y, 20.0f);
        EXPECT_FLOAT_EQ(wide.h, 40.0f);

        const auto up = Compile(R"(<div id="e"></div>)", "#e { top: 10px; bottom: 30px; right: 5px; width: 40px }");
        const Rect tall = up->RectOf("e");
        EXPECT_FLOAT_EQ(tall.x, 1280.0f - 5.0f - 40.0f);
        EXPECT_FLOAT_EQ(tall.y, 10.0f);
        EXPECT_FLOAT_EQ(tall.h, 720.0f - 40.0f);

        for (const char* css : {"#e { left: 10px; right: 30px; width: 100px }", "#e { left: 10px; right: 30px; top: 0; bottom: 0; width: 100px; height: 50px }"}) {
            const auto sized = Compile(R"(<div id="e"></div>)", css);
            EXPECT_EQ(sized->IssuesMentioning("right is ignored"), 1u) << css;
            EXPECT_EQ(sized->Attr("e", "x"), "10") << css;
            EXPECT_EQ(sized->Attr("e", "anchor"), "") << css;
        }
        EXPECT_EQ(Compile(R"(<div id="e"></div>)", "#e { inset: 4px }")->Attr("e", "anchor"), "Stretch");
        const auto corner = Compile(R"(<div id="e"></div>)", "#e { right: 5px; bottom: 6px }");
        EXPECT_EQ(corner->Attr("e", "anchor"), "BottomRight");
        EXPECT_EQ(corner->Attr("e", "x"), "-5");
        EXPECT_EQ(Compile(R"(<div id="e"></div>)", "#e { anchor: top; left: 0; right: 0 }")->IssuesMentioning("opposite sides"), 2u);
    }

    TEST_F(UIWebReportTest, ADeclarationTheElementCannotShowIsReported) {
        for (const char* flex : {"0 0 200px", "1 1 30%", "1 40px"}) {
            EXPECT_EQ(Compile(R"(<div id="e"></div>)", Format("#e {{ flex: {} }}", flex))->IssuesMentioning("basis of flex"), 1u) << flex;
        }
        for (const char* flex : {"1", "1 1 0", "2 0 0%", "1 1 auto", "1 1"}) {
            EXPECT_FALSE(Compile(R"(<div id="e"></div>)", Format("#e {{ flex: {} }}", flex))->report.HasIssues()) << flex;
        }
        for (const char* declaration : {"vertical-align: middle", "text-overflow: ellipsis", "-be-text-fit: shrink", "-be-min-font-size: 10px"}) {
            EXPECT_EQ(Compile(R"(<div id="e"><div></div></div>)", Format("#e {{ {} }}", declaration))->IssuesMentioning("an element with text"), 1u) << declaration;
        }
        EXPECT_FALSE(Compile(R"(<div id="e"><span>a</span></div>)", "#e { font-size: 20px; color: red; text-align: center }")->report.HasIssues());

        const auto media = Compile(R"(<div id="e" hidden></div>)", "@media (orientation: portrait) { #e { display: flex } }");
        EXPECT_EQ(media->IssuesMentioning("hidden wins"), 1u);
        const auto state = Compile(R"(<div id="e" hidden data-state="on"></div>)", "#e.on { visibility: visible }");
        EXPECT_EQ(state->IssuesMentioning("hidden wins"), 1u);
        EXPECT_FALSE(Compile(R"(<div id="e" hidden></div>)", "#e { display: flex }")->report.HasIssues());
    }

    TEST_F(UIWebReportTest, WhatATextDropsOfTheElementsInsideItIsReported) {
        const auto image = Compile(R"(<button id="b"><img src="Coin">Buy</button>)");
        EXPECT_EQ(image->IssuesMentioning("only its characters"), 1u);

        const char* const gold = R"(<p id="p">Gold: <b class="gold">{gold}</b></p>)";
        for (const char* css : {".gold { color: #fc0 }", "@media (orientation: portrait) { .gold { color: #fc0 } }", ".gold:hover { color: #fc0 }"}) {
            EXPECT_EQ(Compile(gold, css)->IssuesMentioning("the style of a <b>"), 1u) << css;
        }
        EXPECT_EQ(Compile(R"(<p>a <b style="font-size: 30px">b</b></p>)")->IssuesMentioning("the style of a <b>"), 1u);
        EXPECT_EQ(Compile(R"(<p data-state="on">a <b>b</b></p>)", ".on b { color: #fc0 }")->IssuesMentioning("the style of a <b>"), 1u);

        const auto named = Compile(R"(<p>a <span id="s" hidden>b</span></p>)");
        EXPECT_EQ(named->IssuesMentioning("id on a <span>"), 1u);
        EXPECT_EQ(named->IssuesMentioning("hidden on a <span>"), 1u);

        const auto quiet = Compile(R"(<p id="p">a <b class="c">b<br></b></p>)",
                                   "* { box-sizing: border-box; margin: 0; padding: 0 } p { color: red; font-size: 20px } .c { color: red; display: inline; border: none }");
        EXPECT_FALSE(quiet->report.HasIssues()) << quiet->report.issues[0].message.c_str();
    }

    TEST_F(UIWebReportTest, MarkupNothingReadsIsReported) {
        for (const char* html : {"loose <div></div>", "<html><body>loose</body></html>"}) {
            EXPECT_EQ(Compile(html)->IssuesMentioning("text outside any element"), 1u) << html;
        }
        const auto marked = Compile("\xEF\xBB\xBF<div></div>");
        EXPECT_FALSE(marked->report.HasIssues()) << marked->report.issues[0].message.c_str();
        EXPECT_EQ(Compile(R"(<button data-acton="Go">Go</button>)")->IssuesMentioning("data-acton is not supported"), 1u);
        EXPECT_EQ(Compile(R"(<div data-steps="2"></div>)")->IssuesMentioning("data-steps is not supported"), 1u);
        EXPECT_EQ(Compile(R"(<body data-bind="v"><div></div></body>)")->IssuesMentioning("data-bind on <body>"), 1u);
        for (const char* link : {R"(<link href="a.css">)", R"(<link rel="styelsheet" href="a.css">)", R"(<link rel="stylesheet">)"}) {
            EXPECT_EQ(Compile(link)->IssuesMentioning("<link>"), 1u) << link;
        }
    }

    TEST_F(UIWebReportTest, AnAttributeNothingReadsIsReportedAndOneForSelectorsOrAccessibilityIsNot) {
        const auto quiet = Compile(R"(<html lang="en"><body><img src="Coin" alt="" role="presentation"><button type="button" aria-label="Go">Go</button></body></html>)");
        EXPECT_FALSE(quiet->report.HasIssues()) << quiet->report.issues[0].message.c_str();

        const auto loud = Compile("<body onload=\"x\">\n<div clas=\"a\">\n<p>a <a href=\"x\">b</a></p></div>\n<div data-widget=\"chart\">\n<div data-series=\"s\" colour=\"red\"></div></div></body>");
        const Pair<const char*, uint32_t> expected[] = {{"onload", 1}, {"clas", 2}, {"href", 3}, {"colour", 5}};
        EXPECT_EQ(loud->report.issues.size(), eastl::size(expected));
        for (const auto& [name, line] : expected) {
            EXPECT_EQ(loud->IssuesMentioning(name), 1u) << name;
            for (const UIWebIssue& issue : loud->report.issues) {
                if (issue.message.find(name) != String::npos) {
                    EXPECT_EQ(issue.line, line) << issue.message.c_str();
                }
            }
        }
    }

    TEST_F(UIWebReportTest, APropertyTheElementDoesNotReadIsReportedOnceForEachLineThatDeclaresIt) {
        const auto compiled = Compile(R"(<span class="x">a</span><span class="x">b</span>)", ".x { caret-color: red }\n.x:hover { caret-color: blue }\n"
                                                                                             "@media (orientation: portrait) { .x { caret-color: lime } }");
        ASSERT_EQ(compiled->report.issues.size(), 3u);
        const char* const values[] = {"red", "blue", "lime"};
        for (uint32_t i = 0; i < 3; ++i) {
            const UIWebIssue& issue = compiled->report.issues[i];
            EXPECT_EQ(issue.source, "css");
            EXPECT_EQ(issue.line, i + 1) << issue.message.c_str();
            EXPECT_NE(issue.message.find(Format("'caret-color: {}' on <span>", values[i])), String::npos) << issue.message.c_str();
        }
    }

    TEST_F(UIWebReportTest, EachPropertyRefusedForOneReasonIsReportedAtItsOwnPlace) {
        const auto block = Compile(R"(<div class="k"></div>)", ".k {\n gap: 8px;\n align-items: center;\n padding: 2px }");
        ASSERT_EQ(block->report.issues.size(), 3u);
        const Pair<const char*, uint32_t> expected[] = {{"'gap: 8px'", 2}, {"'align-items: center'", 3}, {"'padding: 2px'", 4}};
        for (const auto& [declaration, line] : expected) {
            EXPECT_EQ(block->IssuesMentioning(declaration), 1u) << declaration;
            for (const UIWebIssue& issue : block->report.issues) {
                if (issue.message.find(declaration) != String::npos) {
                    EXPECT_EQ(issue.line, line) << issue.message.c_str();
                }
            }
        }

        // An inline declaration wins over the rule, so a note of one winner for all would say nothing of the rule
        const auto rule = Compile(R"(<div class="k" style="padding: 2px"></div>)", "\n.k:hover { gap: 8px }");
        ASSERT_EQ(rule->report.issues.size(), 2u);
        EXPECT_EQ(rule->IssuesMentioning("'gap: 8px' on <div>"), 1u);
        for (const UIWebIssue& issue : rule->report.issues) {
            if (issue.message.find("'gap: 8px'") != String::npos) {
                EXPECT_EQ(issue.source, "css");
                EXPECT_EQ(issue.line, 2u);
            }
        }
    }

    TEST_F(UIWebReportTest, AnInheritedTextPropertyOverAWidgetThatIgnoresItIsNotReported) {
        const auto quiet = Compile(R"(<body><div data-widget="chart"></div><input><div data-widget="segmented" data-bind="v" class="row"></div></body>)",
                                   "body { font-family: Foo; font-weight: bold; line-height: 2; text-align: right } .row { display: flex }");
        EXPECT_EQ(quiet->IssuesMentioning("default font"), 0u);
        EXPECT_EQ(quiet->IssuesMentioning("it has one line"), 0u);
        EXPECT_EQ(quiet->IssuesMentioning("centres its text"), 0u);
        // The same rule matching the parent and the element is the element's own wish too
        EXPECT_EQ(Compile(R"(<div><input></div>)", "* { line-height: 2 }")->IssuesMentioning("it has one line"), 1u);
    }

    TEST_F(UIWebReportTest, TheLookForAnOwnStyleSpendsTheWorkOfTheCompile) {
        String rule = "* {";
        for (size_t i = 0; i < 250; ++i) {
            rule += "margin:0;";
        }
        rule += "}";
        String css = "@media (orientation: portrait) {";
        for (size_t i = 0; i < 64; ++i) {
            css += rule;
        }
        css += "}";
        String html = "<p>";
        for (size_t i = 0; i < 500; ++i) {
            html += "<b>x</b>";
        }
        html += "</p>";
        EXPECT_EQ(Compile(html, css)->IssuesMentioning("too large for this document"), 1u);
    }

    TEST_F(UIWebReportTest, ASheetTheSizeLimitCutsIsReportedOnce) {
        const String padding(UICssParser::kMaxSheetBytes, ' ');
        // The cut falls inside a comment and inside a block: neither is the author's mistake
        for (const char* open : {"#d { color: red }\n/* ", "#d { color: red; "}) {
            const String css = String(open) + padding + "*/ }";
            UIWebReport report;
            const UIWebCompiler::StylesheetLoader loader = [&css](StringView) { return Optional<String>(css); };
            const String xml = UIWebCompiler::Compile(R"(<link rel="stylesheet" href="big.css"><div id="d">text</div>)", loader, report);
            ASSERT_EQ(report.issues.size(), 1u) << open << report.issues.back().message.c_str();
            EXPECT_NE(report.issues[0].message.find("longer than"), String::npos) << report.issues[0].message.c_str();
            EXPECT_TRUE(report.broken) << open;
        }
    }

    TEST_F(UIWebReportTest, TheSearchForWhatShowsAHiddenElementSpendsTheWorkOfTheCompile) {
        String rule = "div {";
        for (size_t i = 0; i < 250; ++i) {
            rule += "display:flex;";
        }
        rule += "}";
        String css;
        for (size_t i = 0; i < 60; ++i) {
            css += rule;
        }
        String html;
        for (size_t i = 0; i < 20; ++i) {
            html += "<div hidden></div>";
        }
        EXPECT_EQ(Compile(html, css)->IssuesMentioning("too large for this document"), 1u);
    }

    TEST_F(UIWebReportTest, ASideOfAChildOfAFlexElementIsReported) {
        const char* const html = R"(<div id="row"><div id="c"></div></div>)";
        const auto base = Compile(html, "#row { display: flex } #c { left: 4px; inset: 2px; bottom: 1px }");
        EXPECT_EQ(base->IssuesMentioning("'left: 4px'"), 0u) << "the later inset has set it again";
        EXPECT_EQ(base->IssuesMentioning("'inset: 2px'"), 1u);
        EXPECT_EQ(base->IssuesMentioning("'bottom: 1px'"), 1u);

        const auto media = Compile(html, "#c { top: 4px } @media (orientation: portrait) { #row { display: flex } }");
        EXPECT_EQ(media->IssuesMentioning("'top: 4px'"), 1u);
        EXPECT_FALSE(Compile(html, "#c { top: 4px } #row { display: block }")->report.HasIssues());
    }

    TEST_F(UIWebReportTest, AGapLonghandThatIsOverriddenIsNotReported) {
        for (const char* html : {R"(<div id="e"></div>)", R"(<div id="e" data-widget="toggle" data-bind="v">On</div>)"}) {
            const auto compiled = Compile(html, "#e { row-gap: 1px; gap: 8px }");
            EXPECT_EQ(compiled->IssuesMentioning("'row-gap: 1px'"), 0u) << html;
            EXPECT_EQ(compiled->IssuesMentioning("'gap: 8px'"), 1u) << html;
        }
    }

}  // namespace BECore::Tests
