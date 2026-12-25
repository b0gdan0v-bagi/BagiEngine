// Named states written in HTML + CSS: `data-state` and class rules become `state:` variants and a `UIStatesComponent`

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/UI/UICanvasLayout.h>
#include <BECore/UI/UIHtmlParser.h>
#include <BECore/UI/UIScreenContent.h>
#include <BECore/UI/UIStatesComponent.h>
#include <BECore/UI/UIVars.h>
#include <BECore/UI/UIWebCompiler.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/UILayoutMatrix.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr Color kRed{255, 0, 0, 255};
        constexpr Color kBlue{0, 0, 255, 255};
        constexpr Color kGreen{0, 255, 0, 255};
        constexpr Color kYellow{255, 255, 0, 255};

        struct Compiled {
            String xml;
            UIWebReport report;
            UIScreenContent content;

            /// The `when` of the variants, in the order they apply
            [[nodiscard]] Vector<String> Conditions() const {
                Vector<String> conditions;
                for (const UIVariant& variant : content.variants) {
                    conditions.push_back(variant.when.ToText());
                }
                return conditions;
            }

            /// What variant @p index sets on @p element; an empty override when it does not name it
            [[nodiscard]] UIElementOverride Set(size_t index, const char* element) const {
                for (const UIElementOverride& override : content.variants.at(index).overrides) {
                    if (override.element == PoolString::Intern(element)) {
                        return override;
                    }
                }
                return {};
            }

            [[nodiscard]] UIElement* Element(const char* name) const {
                for (const auto& element : content.elements) {
                    if (auto* found = element->FindByName(PoolString::Intern(name))) {
                        return found;
                    }
                }
                return nullptr;
            }

            [[nodiscard]] size_t IssuesMentioning(const char* text) const {
                return static_cast<size_t>(std::count_if(report.issues.begin(), report.issues.end(), [text](const UIWebIssue& issue) { return issue.message.find(text) != String::npos; }));
            }
        };

        UniquePtr<Compiled> Compile(const char* html, const String& css) {
            auto compiled = MakeUnique<Compiled>();
            compiled->xml = UIWebCompiler::Compile(Format("<style>{}</style>{}", css.c_str(), html), {}, compiled->report);
            XmlDeserializer deserializer;
            EXPECT_TRUE(deserializer.LoadFromString(compiled->xml)) << compiled->xml.c_str();
            compiled->content.Deserialize(deserializer);
            EXPECT_FALSE(deserializer.HasErrors()) << compiled->xml.c_str();
            return compiled;
        }

        String FirstIssue(const Compiled& compiled) {
            return compiled.report.issues.empty() ? String() : compiled.report.issues.front().message;
        }

        class UIWebStatesTest : public ::testing::Test {
        protected:
            void TearDown() override {
                CoreManager::GetUIVars().Clear();
            }

            /// Lays the screen out for a window of that size, as a canvas does
            void At(const Compiled& compiled, float width, float height) {
                _layout.root->children = compiled.content.elements;
                _layout.variants = compiled.content.variants;
                _context.outputWidth = width;
                _context.outputHeight = height;
                _layout.Invalidate();
                Update();
            }

            void Update() {
                _layout.Update(_context);
            }

            UICanvasLayout _layout;
            UILayoutContext _context;
        };

        constexpr const char* kCards = R"(
<div id="first" class="card" data-state="hinted:puzzle.hinted;warning">
  <span id="title" class="title">One</span>
</div>
<div id="second" class="card">
  <span id="otherTitle" class="title">Two</span>
</div>)";

        const char* const kCardsCss = R"(
.card { left: 0px; width: 300px; height: 100px; background: #000000 }
#second { top: 120px }
.title { left: 10px; top: 10px; width: 200px; height: 40px }
.card.hinted .title { color: #ff0000 }
.hinted { border: 2px solid #00ff00 }
.hinted.warning { border-color: #ffff00 }
@media (orientation: portrait) { .hinted { width: 200px } }
)";

        TEST_F(UIWebStatesTest, ClassRulesOfDeclaredStatesBecomeStateVariantsAndTheBindingOfTheElement) {
            const auto compiled = Compile(kCards, kCardsCss);
            ASSERT_TRUE(compiled->report.issues.empty()) << FirstIssue(*compiled).c_str();
            EXPECT_EQ(compiled->Conditions(), (Vector<String>{"state:hinted", "state:hinted;state:warning", "orientation:portrait;state:hinted"}));

            EXPECT_EQ(Require(compiled->Set(0, "title").paint.textColor), UIColor(kRed));
            EXPECT_EQ(Require(compiled->Set(0, "first").paint.borderWidth), 2.0f);
            EXPECT_FALSE(compiled->Set(1, "first").paint.borderWidth) << "only what the two states change beyond each one";
            EXPECT_EQ(Require(compiled->Set(1, "first").paint.borderColor), UIColor(kYellow));
            EXPECT_EQ(Require(compiled->Set(2, "first").width).value, 200.0f);
            EXPECT_TRUE(compiled->Set(0, "otherTitle").paint.IsEmpty()) << "no card of the second title declares the state";

            const UIStatesComponent* bound = Require(compiled->Element("first")).GetComponent<UIStatesComponent>();
            ASSERT_NE(bound, nullptr);
            EXPECT_EQ(bound->bind, "hinted:puzzle.hinted") << "`warning` has no variable: only code turns it on";
        }

        TEST_F(UIWebStatesTest, TheCompiledScreenFollowsTheVariableAndTheCodeAsCssWouldOnEveryShape) {
            const auto compiled = Compile(kCards, kCardsCss);
            At(*compiled, 1280.0f, 720.0f);
            UIElement& first = Require(compiled->Element("first"));
            UIElement& title = Require(compiled->Element("title"));
            EXPECT_FALSE(title.activePaint.textColor);

            CoreManager::GetUIVars().Set("puzzle.hinted"_intern, "true");
            Update();
            EXPECT_EQ(Require(title.activePaint.textColor), UIColor(kRed));
            EXPECT_EQ(Require(first.activePaint.borderColor), UIColor(kGreen));
            EXPECT_FALSE(Require(compiled->Element("otherTitle")).activePaint.textColor);

            first.SetState("warning"_intern, true);
            Update();
            EXPECT_EQ(Require(first.activePaint.borderColor), UIColor(kYellow));
            EXPECT_EQ(Require(first.activePaint.borderWidth), 2.0f);
            EXPECT_EQ(first.rect.w, 300.0f);

            At(*compiled, 720.0f, 1280.0f);
            EXPECT_EQ(first.rect.w, 200.0f) << "the media block and the state together";
            const auto failures = ValidateOnMatrix(_layout);
            EXPECT_TRUE(failures.empty()) << DescribeMatrixFailures(failures).c_str();
        }

        TEST_F(UIWebStatesTest, TheMoreSpecificRuleWinsWhateverOrderTheStatesAreAskedIn) {
            const auto compiled = Compile(R"(<div id="box" data-state="a;b;c"></div>)", "div { width: 10px; height: 10px; background: #000000 }"
                                                                                        "#box.a { background: #ff0000 }"
                                                                                        ".b { background: #0000ff }"
                                                                                        ".c { background: #00ff00 }"
                                                                                        "#box.b:hover { background: #ffffff }"
                                                                                        ".a.b { border: 1px solid #ffffff }");
            At(*compiled, 1280.0f, 720.0f);
            UIElement& box = Require(compiled->Element("box"));
            box.SetState("c"_intern, true);
            box.SetState("b"_intern, true);
            Update();
            EXPECT_EQ(Require(box.activePaint.color), UIColor(kGreen)) << "equal specificity: the later rule";
            box.SetState("a"_intern, true);
            Update();
            EXPECT_EQ(Require(box.activePaint.color), UIColor(kRed)) << "an id beats two classes, whatever the rule that joins them says";
            EXPECT_EQ(Require(box.activePaint.borderWidth), 1.0f);
        }

        TEST_F(UIWebStatesTest, PseudoClassesInAStateRuleGiveTheStateColorsAndAMediaBlockThatPaintsKeepsThem) {
            const auto compiled = Compile(R"(<button id="ok" data-state="hinted">OK</button>)", "#ok { width: 100px; height: 60px; background: #000000 }"
                                                                                                "#ok:hover { background: #0000ff }"
                                                                                                ".hinted { background: #ff0000 }"
                                                                                                "#ok.hinted:active { background: #ffff00 }"
                                                                                                "@media (orientation: portrait) { #ok { width: 80px } }");
            ASSERT_TRUE(compiled->report.issues.empty()) << FirstIssue(*compiled).c_str();
            ASSERT_EQ(compiled->Conditions(), (Vector<String>{"orientation:portrait", "state:hinted"}));
            EXPECT_TRUE(compiled->Set(0, "ok").paint.IsEmpty()) << "a block that paints nothing leaves the colors of the states alone";
            const UIPaintOverride hinted = compiled->Set(1, "ok").paint;
            EXPECT_EQ(Require(hinted.pressedColor), UIColor(kYellow));
            // `#ok:hover` beats `.hinted`, as in a browser
            EXPECT_FALSE(hinted.hoverColor);
            EXPECT_EQ(Require(compiled->Element("ok")).hoverColor, UIColor(kBlue));
        }

        TEST_F(UIWebStatesTest, TheTextAndTheTintOfAComposedControlGoToItsParts) {
            const auto compiled = Compile(R"(<div id="row" data-state="hinted" style="width: 300px; height: 200px">
  <button id="buy" data-icon="coin">Buy</button>
  <div id="sound" data-widget="toggle" data-bind="sound.on">Sound</div>
</div>)",
                                          ".hinted button { color: #ff0000 } .hinted #sound { color: #ff0000 }");
            ASSERT_EQ(compiled->content.variants.size(), 1u);
            EXPECT_EQ(Require(compiled->Set(0, "buyCaption").paint.textColor), UIColor(kRed));
            EXPECT_EQ(Require(compiled->Set(0, "buyIcon").paint.tint), UIColor(kRed));
            EXPECT_EQ(Require(compiled->Set(0, "soundCaption").paint.textColor), UIColor(kRed));
            EXPECT_TRUE(compiled->Set(0, "buy").paint.IsEmpty());
        }

        TEST_F(UIWebStatesTest, ARuleThatTakesTheBoxAwayOverridesItWithNothing) {
            const auto compiled = Compile(R"(<div id="box" data-state="plain"></div>)",
                                          "#box { width: 10px; height: 10px; border: 2px solid #00ff00; box-shadow: 0 2px 4px #000000; background: linear-gradient(#ff0000, #0000ff) }"
                                          "#box.plain { border: none; box-shadow: none; background: #00ff00 }");
            ASSERT_TRUE(compiled->report.issues.empty()) << FirstIssue(*compiled).c_str();
            const UIPaintOverride paint = compiled->Set(0, "box").paint;
            EXPECT_EQ(Require(paint.borderWidth), 0.0f);
            EXPECT_EQ(Require(paint.shadow).spec.color.a, 0);
            EXPECT_EQ(Require(paint.color), UIColor(kGreen));
            EXPECT_EQ(Require(paint.gradientColor), UIColor(kGreen)) << "a flat fill is a gradient of one color";
        }

        TEST_F(UIWebStatesTest, AStateRuleShowsAnElementAndAStateThatFadesTakesTheTimeOfTheTransition) {
            const auto compiled =
                Compile(R"(<div id="card" class="card" data-state="hinted;dim"><div id="mark" class="mark"></div></div>)", ".card { width: 100px; height: 100px; background: #000000 }"
                                                                                                                           ".mark { width: 10px; height: 10px; display: none }"
                                                                                                                           ".hinted .mark { display: block }"
                                                                                                                           "#card.dim { opacity: 0.5; transition: opacity 200ms }");
            ASSERT_TRUE(compiled->report.issues.empty()) << FirstIssue(*compiled).c_str();
            EXPECT_EQ(compiled->Set(0, "mark").visible, Optional<bool>(true));
            EXPECT_EQ(Require(compiled->Set(1, "card").paint.opacity), 0.5f);
            EXPECT_EQ(Require(compiled->Element("card")).stateDuration, 0.2f);
        }

        TEST_F(UIWebStatesTest, WhatAStateCannotDoIsReported) {
            const auto compiled = Compile(R"(<div id="box" class="hinted" data-state="hinted;two words">
  <div id="inner" data-state="hinted"><span>a <b data-state="bold">b</b></span></div>
</div>)",
                                          "#box { width: 100px; height: 100px } .warm { color: red } #inner { width: 10px; height: 10px } #inner.hinted { display: flex }");
            EXPECT_EQ(compiled->IssuesMentioning("is both a class and a state"), 1u);
            EXPECT_EQ(compiled->IssuesMentioning("on an ancestor"), 1u);
            EXPECT_EQ(compiled->IssuesMentioning("is not a state name"), 1u);
            EXPECT_EQ(compiled->IssuesMentioning("data-state on a <b>"), 1u);
            EXPECT_EQ(compiled->IssuesMentioning("a rule of the state 'hinted' changes 'layout'"), 1u);
        }

        TEST_F(UIWebStatesTest, OnlyAStateOfAnAncestorIsReportedAsDeclaredAbove) {
            const auto compiled = Compile(R"(<div data-state="a">
<div data-state="b"></div>
<div data-state="b"></div>
<div><span data-state="a">x</span></div>
</div>
<div data-state="a;b"></div>)",
                                          "");
            EXPECT_EQ(compiled->IssuesMentioning("on an ancestor"), 1u) << "siblings and what is closed are not above";
        }

        TEST_F(UIWebStatesTest, AStateRepeatedAtTheDepthAndStateLimitsIsFoundAbove) {
            String states;
            for (size_t i = 0; i < UIStatesComponent::kMaxBindings; ++i) {
                FormatTo(eastl::back_inserter(states), "s{};", i);
            }
            String html = R"(<div data-state="top">)";
            for (size_t i = 2; i < UIHtmlParser::kMaxDepth; ++i) {
                FormatTo(eastl::back_inserter(html), R"(<div data-state="{}">)", states.c_str());
            }
            html += R"(<div data-state="top">)";
            for (size_t i = 0; i < UIHtmlParser::kMaxDepth; ++i) {
                html += "</div>";
            }
            const auto compiled = Compile(html.c_str(), "");
            EXPECT_EQ(compiled->IssuesMentioning("the state 'top' is declared here and on an ancestor"), 1u);
        }

        TEST_F(UIWebStatesTest, WhatAMediaBlockCannotChangeIsNotBlamedOnTheStatesItMeets) {
            const auto compiled =
                Compile(R"(<div id="box" data-state="hinted"></div>)", "#box { width: 100px; height: 100px } .hinted { opacity: 0.5 } @media (orientation: portrait) { #box { display: flex } }");
            EXPECT_EQ(compiled->report.issues.size(), 1u) << FirstIssue(*compiled).c_str();
        }

        TEST_F(UIWebStatesTest, StatesPastTheLimitsAreLeftOutAndReported) {
            String states;
            String css = "#box { width: 10px; height: 10px }";
            String classes;
            for (size_t i = 0; i <= UIWebCompiler::kMaxStateSets; ++i) {
                FormatTo(eastl::back_inserter(states), "s{};", i);
                FormatTo(eastl::back_inserter(css), ".s{} {{ width: {}px }}", i, 20 + i);
            }
            for (size_t i = 0; i <= UIVariantCondition::kMaxStates; ++i) {
                FormatTo(eastl::back_inserter(classes), ".s{}", i);
            }
            css += classes + " { height: 20px }";
            const auto compiled = Compile(Format(R"(<div id="box" data-state="{}"></div>)", states.c_str()).c_str(), css);
            static_assert(UIWebCompiler::kMaxStateSets + 1 > UIStatesComponent::kMaxBindings, "the two limits are passed by one list of states");
            EXPECT_EQ(compiled->IssuesMentioning("data-state declares more than"), 1u);
            EXPECT_EQ(compiled->IssuesMentioning("states together"), 1u);
            EXPECT_LE(compiled->content.variants.size(), UIWebCompiler::kMaxStateSets);

            String second;
            String many = "#a { width: 10px } #b { width: 10px }";
            for (size_t i = 0; i < UIStatesComponent::kMaxBindings; ++i) {
                FormatTo(eastl::back_inserter(second), "t{};", i);
                FormatTo(eastl::back_inserter(many), ".t{} {{ height: {}px }}", i, 20 + i);
            }
            many += ".t0.t1 { height: 5px }";
            const auto sets = Compile(Format(R"(<div id="a" data-state="{}"></div>)", second.c_str()).c_str(), many);
            EXPECT_EQ(sets->IssuesMentioning("sets of states"), 1u);
            EXPECT_EQ(sets->content.variants.size(), UIWebCompiler::kMaxStateSets);
        }

    }  // namespace

}  // namespace BECore::Tests
