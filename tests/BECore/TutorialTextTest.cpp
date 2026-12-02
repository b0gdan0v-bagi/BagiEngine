// The text of a tutorial's active step (Tutorial/TutorialText.h): its words from the string table, its values and their explanations,
// when it is made again and what an unchanged one costs.

#include <BECore/Tutorial/TutorialRunner.h>
#include <BECore/TutorialTestSupport.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// A library, its scripted game with a counter for the view, a runner over both and a table of two languages
        struct Play {
            explicit Play(StringView xml) : library(RequireTutorials(xml)) {
                if (library.context.Size() > 0) {
                    game.context.Set(0, game.view, &version);
                }
                Add("tutorial.need", "You need {n} more tiles", "Нужно ещё костей: {n}");
                Add("values.per", "{0} per {1}", "{0} за {1}");
                Add("values.label.view.turn", "level", "уровень");
                Add("suit.bamboo", "bamboo", "бамбук");
            }

            void Add(StringView key, StringView english, StringView russian) {
                EXPECT_TRUE(game.strings.Set("en"_intern, key, english));
                EXPECT_TRUE(game.strings.Set("ru"_intern, key, russian));
            }

            /// Starts the tutorial and makes its first step active
            void Activate() {
                const auto started = runner.Start("t");
                ASSERT_TRUE(started.has_value()) << started.error().message.c_str();
                runner.Update();
                ASSERT_EQ(runner.GetPhase(), TutorialPhase::Active);
            }

            /// The text after one more update
            [[nodiscard]] StringView Updated() {
                runner.Update();
                return runner.GetText();
            }

            const TutorialLibrary library;
            ScriptedTutorialGame game{library};
            TutorialProgress progress;
            TutorialRunner runner{library, game, progress, game.strings};
            uint64_t version = 0;
        };

        String NeedStep(StringView arg) {
            return OneTutorial(Format(R"(<step id="a" confirm="true" text="tutorial.need"><args>{}</args></step>)", arg));
        }

    }  // namespace

    TEST(TutorialTextTest, TheTextFollowsTheValuesAndTheLanguage) {
        Play play(NeedStep(R"(<arg name="n"><integer expr="view.needed"/></arg>)"));
        play.game.view.needed = 3;
        ASSERT_TRUE(play.runner.Start("t").has_value());
        EXPECT_EQ(play.runner.GetText(), "") << "a step that waits shows nothing";
        play.runner.Update();
        EXPECT_EQ(play.runner.GetText(), "You need 3 more tiles");

        const uint64_t shown = play.runner.GetVersion();
        EXPECT_EQ(play.Updated(), "You need 3 more tiles");
        EXPECT_EQ(play.runner.GetVersion(), shown);

        play.game.view.needed = 2;
        EXPECT_EQ(play.Updated(), "You need 2 more tiles");
        EXPECT_GT(play.runner.GetVersion(), shown);

        const uint64_t english = play.runner.GetVersion();
        ASSERT_TRUE(play.game.strings.SetLanguage("ru"_intern));
        EXPECT_EQ(play.Updated(), "Нужно ещё костей: 2");
        EXPECT_GT(play.runner.GetVersion(), english);

        ASSERT_TRUE(play.runner.Confirm());
        EXPECT_EQ(play.runner.GetText(), "");
    }

    TEST(TutorialTextTest, EachKindOfArgumentShowsItsValue) {
        Play play(OneTutorial(R"(<step id="a" confirm="true" text="tutorial.all"><args>
            <arg name="count" integer="4"/>
            <arg name="share"><number from="view.share"/></arg>
            <arg name="sum"><number expr="view.share * 2.0"/></arg>
            <arg name="raw"><word from="view.suit"/></arg>
            <arg name="named" key="true"><word from="view.suit"/></arg>
            <arg name="lost" key="true" word="suit.none"/>
        </args></step>)"));
        play.Add("tutorial.all", "{count} {share} {sum} {raw} {named} {lost} {other}", "{named}");
        play.game.view.share = 0.25f;
        play.game.view.suit = "suit.bamboo"_intern;
        ASSERT_NO_FATAL_FAILURE(play.Activate());
        EXPECT_EQ(play.runner.GetText(), "4 0.25 0.5 suit.bamboo bamboo suit.none {other}") << "a missing key is the key, a name with no argument stays";
        ASSERT_TRUE(play.game.strings.SetLanguage("ru"_intern));
        EXPECT_EQ(play.Updated(), "бамбук");
    }

    TEST(TutorialTextTest, AStepWithoutATextShowsNothingAndAMissingKeyShowsAsTheKey) {
        Play play(OneTutorial(R"(<step id="a" confirm="true"/><step id="b" confirm="true" text="tutorial.absent"/>)"));
        ASSERT_NO_FATAL_FAILURE(play.Activate());
        EXPECT_EQ(play.runner.GetText(), "");
        ASSERT_TRUE(play.runner.Confirm());
        EXPECT_EQ(play.Updated(), "tutorial.absent");
    }

    TEST(TutorialTextTest, AnExplainedValueShowsTheWordsOfItsParts) {
        Play play(NeedStep(R"(<arg name="n" explain="true"><integer expr="10 + 2 * view.turn"/></arg>)"));
        play.game.view.turn = 1;
        ASSERT_NO_FATAL_FAILURE(play.Activate());
        EXPECT_EQ(play.runner.GetText(), "You need 12 (10 + 2 per level) more tiles");
        ASSERT_TRUE(play.game.strings.SetLanguage("ru"_intern));
        EXPECT_EQ(play.Updated(), "Нужно ещё костей: 12 (10 + 2 за уровень)");
    }

    TEST(TutorialTextTest, TheCounterOfALevelRemakesAnExplanationWhoseValueStayed) {
        // The parts of a sum over a list follow the list, so they can change under an unchanged value
        Play play(NeedStep(R"x(<arg name="n" explain="true"><integer expr="sum(view.ranks, r, r)"/></arg>)x"));
        play.game.view.ranks = {5};
        ASSERT_NO_FATAL_FAILURE(play.Activate());
        const String before(play.runner.GetText());

        play.game.view.ranks = {2, 3};
        EXPECT_EQ(play.Updated(), StringView(before)) << "neither the value nor the counter moved";
        ++play.version;
        EXPECT_NE(play.Updated(), StringView(before));

        // With no counter the value alone is watched
        play.game.context.Set(0, play.game.view);
        const String unversioned(play.Updated());
        play.game.view.ranks = {5};
        EXPECT_EQ(play.Updated(), StringView(unversioned));
        play.game.view.ranks = {6};
        EXPECT_NE(play.Updated(), StringView(unversioned));
    }

    TEST(TutorialTextTest, AValueTheContextCannotGiveIsAQuestionMark) {
        Play play(R"(<Tutorials>
            <context><level name="view" type="TutorialTestView"/><level name="other" type="TutorialTestView"/></context>
            <tutorials><tutorial id="t"><steps><step id="a" confirm="true" text="tutorial.both"><args>
                <arg name="here" explain="true"><integer from="view.needed"/></arg>
                <arg name="gone" explain="true"><integer expr="other.needed + 1"/></arg>
                <arg name="word"><word from="other.suit"/></arg>
                <arg name="fixed" integer="7"/>
            </args></step></steps></tutorial></tutorials></Tutorials>)");
        play.Add("tutorial.both", "{here} {gone} {word} {fixed}", "");
        play.game.view.needed = 2;
        ASSERT_NO_FATAL_FAILURE(play.Activate());
        EXPECT_EQ(play.runner.GetText(), "2 ? ? 7");

        play.game.readable = false;
        EXPECT_EQ(play.Updated(), "? ? ? 7");
    }

    TEST(TutorialTextTest, AnArgumentThatCannotBeShownIsRefused) {
        struct Case {
            StringView arg;
            StringView problem;
        };
        constexpr Case kCases[] = {
            {R"(<arg integer="1"/>)", "arg #1: has no name"},
            {R"(<arg name="n" integer="1"/><arg name="n" integer="2"/>)", "an earlier arg has this name"},
            {R"(<arg name="n"/>)", "needs exactly one of"},
            {R"(<arg name="n" integer="1" number="2"/>)", "needs exactly one of"},
            {R"(<arg name="n" integer="1" key="true"/>)", "'key' is for a 'word'"},
            {R"(<arg name="n" word="a" explain="true"/>)", "'explain' is for"},
            {R"(<arg name="n"><integer expr="view.share"/></arg>)", "column"},
        };
        for (const Case& refused : kCases) {
            const auto loaded = ReadTutorialXml(NeedStep(refused.arg));
            ASSERT_FALSE(loaded.has_value()) << String(refused.arg).c_str();
            const String problems = JoinTutorialProblems(loaded.error());
            EXPECT_NE(StringView(problems).find(refused.problem), StringView::npos) << problems.c_str();
        }
    }

    TEST(TutorialTextTest, AnUpdateThatLeavesTheTextAsItIsAllocatesNothing) {
        Play play(OneTutorial(R"(<step id="a" confirm="true" text="tutorial.steady"><args>
            <arg name="n" explain="true"><integer expr="10 + 2 * view.turn"/></arg>
            <arg name="share"><number expr="view.share * 2.0"/></arg>
            <arg name="named" key="true"><word from="view.suit"/></arg>
        </args></step>)"));
        play.Add("tutorial.steady", "A long line of text with {n}, {share} and {named} in it", "");
        play.game.view.suit = "suit.bamboo"_intern;
        ASSERT_NO_FATAL_FAILURE(play.Activate());
        ExpectNoAllocations([&play] {
            for (int32_t frame = 0; frame < 8; ++frame) {
                play.runner.Update();
            }
        });
    }

}  // namespace BECore::Tests
