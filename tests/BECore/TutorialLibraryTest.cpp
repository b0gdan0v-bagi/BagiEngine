// The data of a tutorial and its loader (Tutorial/TutorialData.h, TutorialLibrary.h): the grammar, XML and binary, the refusals. The
// generated code of the tutorial test types is included here only; the other tutorial tests find the types by name.

#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/TutorialTestSupport.h>
#include <BECore/TutorialTestTypes.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Generated/TutorialTestTypes.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kExample = R"(<Tutorials>
  <context view="TutorialTestView"/>
  <tutorials>
    <tutorial id="firstHand">
      <steps>
        <step id="draw" confirm="true" text="tutorial.draw"/>
        <step id="pung" doneEvent="TutorialTestClaimed" text="tutorial.pung">
          <when expr="view.canPung"/>
          <done expr="view.melds > 0"/>
          <branches><branch to="end"><when expr="view.melds > 3"/></branch></branches>
        </step>
      </steps>
    </tutorial>
  </tutorials>
</Tutorials>)";

        /// Every field of a step away from its default, and a `done` that is written and false
        constexpr StringView kEveryField = R"(
            <step id="a" startEvent="TutorialTestClaimed" doneEvent="TutorialTestClaimed" confirm="true" repeat="true" text="tutorial.a" next="b" done="false" when="false" input="Target" dim="true">
              <situation name="deal" argument="pung hand"/>
              <target canvas="Panel" element="Plate/Burst"/>
              <keepClear node="Table/Hand"/>
              <args>
                <arg name="n" explain="true"><integer expr="view.needed + 1"/></arg>
                <arg name="share" number="0.5"/>
                <arg name="suit" key="true"><word from="view.suit"/></arg>
              </args>
              <branches><branch to="end"/><branch to="a"><when from="view.canPung"/></branch></branches>
            </step>
            <step id="b" confirm="true"/>)";

        /// Each kind of thing a target and a `keepClear` can name, and a step that names nothing
        constexpr StringView kTargets = R"(
            <step id="element" confirm="true" input="Target" dim="true"><target canvas="Panel" element="ControlsPlate/Burst"/><keepClear node="Sprites/Hand"/></step>
            <step id="node" confirm="true" input="Target"><target node="Sprites/Gem"/><keepClear rect="hand"/></step>
            <step id="rect" confirm="true" dim="true" plate="Above"><target rect="fountain"/><keepClear canvas="Panel" element="Hand"/></step>
            <step id="none" confirm="true"><keepClear/></step>)";

        String SaveXml(const TutorialLibrary& library) {
            XmlSerializer serializer;
            library.Serialize(serializer);
            return serializer.SaveToString();
        }

        void ExpectEveryField(const TutorialLibrary& library) {
            const TutorialDefinition& tutorial = Require(library.Find("t"));
            ASSERT_EQ(tutorial.steps.size(), 2u);
            const TutorialStep& step = tutorial.steps[0];
            EXPECT_EQ(step.id, "a"_intern);
            EXPECT_EQ(step.startEvent, "TutorialTestClaimed"_intern);
            EXPECT_EQ(step.doneEvent, "TutorialTestClaimed"_intern);
            EXPECT_TRUE(step.confirm);
            EXPECT_TRUE(step.repeat);
            EXPECT_EQ(step.text, "tutorial.a"_intern);
            EXPECT_EQ(step.next, "b"_intern);
            EXPECT_EQ(step.situation.name, "deal"_intern);
            EXPECT_EQ(step.situation.argument, "pung hand");
            EXPECT_EQ(step.target.canvas, "Panel");
            EXPECT_EQ(step.target.element, "Plate/Burst");
            EXPECT_EQ(step.keepClear.node, "Table/Hand");
            EXPECT_EQ(step.input, TutorialInput::Target);
            EXPECT_TRUE(step.dim);
            ASSERT_EQ(step.args.size(), 3u);
            EXPECT_EQ(step.args[0].name, "n"_intern);
            EXPECT_TRUE(step.args[0].explain);
            EXPECT_EQ(Require(step.args[0].integer).Kind(), ValueKind::Program);
            EXPECT_FALSE(step.args[0].number.has_value());
            EXPECT_EQ(Require(step.args[1].number), Value<float>(0.5f));
            EXPECT_FALSE(step.args[1].integer.has_value());
            EXPECT_TRUE(step.args[2].key);
            EXPECT_TRUE(Require(step.args[2].word).IsSlot());
            EXPECT_EQ(step.when, Value<bool>(false));
            EXPECT_EQ(Require(step.done), Value<bool>(false));
            ASSERT_EQ(step.branches.size(), 2u);
            EXPECT_EQ(step.branches[0].to, TutorialNames::end);
            EXPECT_EQ(step.branches[0].when, Value<bool>(true));
            EXPECT_TRUE(step.branches[1].when.IsSlot());
            EXPECT_FALSE(tutorial.steps[1].done.has_value());
        }

        void ExpectTargets(const TutorialLibrary& library) {
            const TutorialDefinition& tutorial = Require(library.Find("t"));
            ASSERT_EQ(tutorial.steps.size(), 4u);
            const TutorialStep& element = tutorial.steps[0];
            EXPECT_EQ(element.target.canvas, "Panel");
            EXPECT_EQ(element.target.element, "ControlsPlate/Burst");
            EXPECT_TRUE(element.target.node.empty());
            EXPECT_TRUE(element.target.rect.Empty());
            EXPECT_EQ(element.input, TutorialInput::Target);
            EXPECT_TRUE(element.dim);
            EXPECT_EQ(tutorial.steps[1].target.node, "Sprites/Gem");
            EXPECT_TRUE(tutorial.steps[1].target.element.empty());
            EXPECT_FALSE(tutorial.steps[1].dim);
            EXPECT_EQ(tutorial.steps[2].target.rect, "fountain"_intern);
            EXPECT_EQ(tutorial.steps[2].input, TutorialInput::All);
            EXPECT_EQ(tutorial.steps[2].plate, TutorialPlateSide::Above);
            EXPECT_EQ(element.plate, TutorialPlateSide::Below);
            EXPECT_EQ(element.keepClear.node, "Sprites/Hand");
            EXPECT_EQ(tutorial.steps[1].keepClear.rect, "hand"_intern);
            EXPECT_EQ(tutorial.steps[2].keepClear.canvas, "Panel");
            EXPECT_EQ(tutorial.steps[2].keepClear.element, "Hand");
            EXPECT_TRUE(tutorial.steps[3].keepClear.IsEmpty());
            EXPECT_TRUE(tutorial.steps[3].target.IsEmpty());
            EXPECT_EQ(tutorial.steps[3].input, TutorialInput::All);
            EXPECT_FALSE(tutorial.steps[3].dim);
        }

        void ExpectRefused(StringView xml, StringView part) {
            const auto loaded = ReadTutorialXml(xml);
            ASSERT_FALSE(loaded.has_value()) << String(xml).c_str();
            const String problems = JoinTutorialProblems(loaded.error());
            EXPECT_NE(StringView(problems).find(part), StringView::npos) << "no '" << String(part).c_str() << "' in:\n" << problems.c_str();
        }

    }  // namespace

    TEST(TutorialLibraryTest, TheExampleLoadsWithItsConditionsLinked) {
        const auto loaded = ReadTutorialXml(kExample);
        ASSERT_TRUE(loaded.has_value()) << JoinTutorialProblems(loaded.error()).c_str();
        const TutorialDefinition& tutorial = Require(loaded->Find("firstHand"));
        ASSERT_EQ(tutorial.steps.size(), 2u);
        EXPECT_TRUE(tutorial.steps[0].confirm);
        EXPECT_EQ(tutorial.steps[0].when, Value<bool>(true));
        EXPECT_FALSE(tutorial.steps[0].done.has_value());
        EXPECT_TRUE(tutorial.steps[1].when.IsSlot());
        EXPECT_EQ(Require(tutorial.steps[1].done).Kind(), ValueKind::Program);
        ASSERT_EQ(tutorial.steps[1].branches.size(), 1u);
        EXPECT_EQ(tutorial.steps[1].branches[0].to, TutorialNames::end);
        EXPECT_EQ(loaded->context.Size(), 1u);
    }

    TEST(TutorialLibraryTest, AConditionMayReadANamedFormulaOfTheDocument) {
        const auto loaded = ReadTutorialXml(R"(<Tutorials><context view="TutorialTestView"/><formulas><formula name="Claimed" expr="view.melds > 0"/></formulas>
            <tutorials><tutorial id="t"><steps><step id="a"><done expr="Claimed"/></step></steps></tutorial></tutorials></Tutorials>)");
        ASSERT_TRUE(loaded.has_value()) << JoinTutorialProblems(loaded.error()).c_str();
        EXPECT_EQ(Require(loaded->tutorials[0].steps[0].done).Reads(), LevelBit(0));
    }

    TEST(TutorialLibraryTest, XmlRoundTripKeepsEveryField) {
        const auto first = ReadTutorialXml(OneTutorial(kEveryField));
        ASSERT_TRUE(first.has_value()) << JoinTutorialProblems(first.error()).c_str();
        const String saved = SaveXml(*first);
        const auto second = ReadTutorialXml(saved);
        ASSERT_TRUE(second.has_value()) << JoinTutorialProblems(second.error()).c_str() << saved.c_str();
        ASSERT_NO_FATAL_FAILURE(ExpectEveryField(*second));
        EXPECT_EQ(SaveXml(*second), saved);
    }

    TEST(TutorialLibraryTest, BinaryRoundTripKeepsEveryField) {
        const auto first = ReadTutorialXml(OneTutorial(kEveryField));
        ASSERT_TRUE(first.has_value()) << JoinTutorialProblems(first.error()).c_str();
        BinarySerializer serializer;
        first->Serialize(serializer);
        BinaryDeserializer reader;
        ASSERT_TRUE(reader.LoadFromBuffer(serializer.GetData()));
        const auto second = ReadTutorialLibrary(reader, "binary");
        ASSERT_TRUE(second.has_value()) << JoinTutorialProblems(second.error()).c_str();
        ASSERT_NO_FATAL_FAILURE(ExpectEveryField(*second));
        EXPECT_EQ(SaveXml(*second), SaveXml(*first));
    }

    TEST(TutorialLibraryTest, EveryKindOfTargetLoadsAndRoundTrips) {
        const auto loaded = ReadTutorialXml(OneTutorial(kTargets));
        ASSERT_TRUE(loaded.has_value()) << JoinTutorialProblems(loaded.error()).c_str();
        ASSERT_NO_FATAL_FAILURE(ExpectTargets(*loaded));

        const auto fromXml = ReadTutorialXml(SaveXml(*loaded));
        ASSERT_TRUE(fromXml.has_value()) << JoinTutorialProblems(fromXml.error()).c_str();
        ASSERT_NO_FATAL_FAILURE(ExpectTargets(*fromXml));

        BinarySerializer serializer;
        loaded->Serialize(serializer);
        BinaryDeserializer reader;
        ASSERT_TRUE(reader.LoadFromBuffer(serializer.GetData()));
        const auto fromBinary = ReadTutorialLibrary(reader, "binary");
        ASSERT_TRUE(fromBinary.has_value()) << JoinTutorialProblems(fromBinary.error()).c_str();
        ASSERT_NO_FATAL_FAILURE(ExpectTargets(*fromBinary));
    }

    TEST(TutorialLibraryTest, ATargetNamesOneThing) {
        ExpectRefused(OneTutorial(R"(<step id="a" confirm="true"><target canvas="Panel" element="Burst" node="Gem"/></step>)"), "step 'a': the target names more than one");
        ExpectRefused(OneTutorial(R"(<step id="a" confirm="true"><target node="Gem" rect="fountain"/></step>)"), "more than one");
        ExpectRefused(OneTutorial(R"(<step id="a" confirm="true"><target element="Burst"/></step>)"), "one of 'canvas' and 'element' without the other");
        ExpectRefused(OneTutorial(R"(<step id="a" confirm="true"><target canvas="Panel"/></step>)"), "one of 'canvas' and 'element' without the other");
        ExpectRefused(OneTutorial(R"(<step id="a" confirm="true"><keepClear node="Gem" rect="hand"/></step>)"), "step 'a': the keepClear names more than one");
        ExpectRefused(OneTutorial(R"(<step id="a" confirm="true"><keepClear element="Hand"/></step>)"), "the keepClear has one of 'canvas' and 'element' without the other");
    }

    TEST(TutorialLibraryTest, InputForTheTargetOnlyNeedsATarget) {
        ExpectRefused(OneTutorial(R"(<step id="a" confirm="true" input="Target"/>)"), "step 'a': input 'Target' needs a target");
        ExpectRefused(OneTutorial(R"(<step id="a" confirm="true" input="Nothing"/>)"), "Nothing");
    }

    TEST(TutorialLibraryTest, AMisspeltKeyRefusesTheDocument) {
        // Left a warning, the step would load with the `when` that is always true
        ExpectRefused(OneTutorial(R"(<step id="a" confirm="true"><wehn expr="view.canPung"/></step>)"), "wehn");
        ExpectRefused(OneTutorial(R"(<step id="a" confirm="true"><target nod="Gem"/></step>)"), "nod");
    }

    TEST(TutorialLibraryTest, AConditionThatDoesNotCompileRefusesTheDocument) {
        ExpectRefused(OneTutorial(R"(<step id="a" confirm="true"><when expr="view.melds >"/></step>)"), "column");
        ExpectRefused(OneTutorial(R"(<step id="a" confirm="true"><done expr="view.nothing > 0"/></step>)"), "nothing");
        ExpectRefused(OneTutorial(R"(<step id="a" confirm="true"><branches><branch to="end"><when from="view.melds"/></branch></branches></step>)"), "view.melds");
    }

    TEST(TutorialLibraryTest, ABooleanThatIsNoneRefusesTheDocument) {
        ExpectRefused(OneTutorial(R"(<step id="a" confirm="true" when="ture"/>)"), "ture");
    }

    TEST(TutorialLibraryTest, IdsAreThereAndUnique) {
        ExpectRefused(TutorialDocument(R"(<tutorial><steps><step id="a" confirm="true"/></steps></tutorial>)"), "tutorial #1: has no id");
        ExpectRefused(TutorialDocument(R"(<tutorial id="t"><steps><step id="a" confirm="true"/></steps></tutorial><tutorial id="t"><steps><step id="a" confirm="true"/></steps></tutorial>)"),
                      "tutorial 't': an earlier tutorial has this id");
        ExpectRefused(TutorialDocument(R"(<tutorial id="t"/>)"), "tutorial 't': has no step");
        ExpectRefused(OneTutorial(R"(<step confirm="true"/>)"), "step #1: has no id");
        ExpectRefused(OneTutorial(R"(<step id="a" confirm="true"/><step id="a" confirm="true"/>)"), "step 'a': an earlier step has this id");
        ExpectRefused(OneTutorial(R"(<step id="end" confirm="true"/>)"), "reserved");
    }

    TEST(TutorialLibraryTest, ATargetNamesAStepOfItsTutorialOrTheEnd) {
        ExpectRefused(OneTutorial(R"(<step id="a" confirm="true" next="b"/>)"), "tutorial 't', step 'a': next 'b'");
        ExpectRefused(OneTutorial(R"(<step id="a" confirm="true"><branches><branch to="b"/></branches></step>)"), "branch to 'b'");
        ExpectRefused(OneTutorial(R"(<step id="a" confirm="true"><branches><branch/></branches></step>)"), "branch to ''");
        // A step of another tutorial is no target
        ExpectRefused(TutorialDocument(R"(<tutorial id="t"><steps><step id="a" confirm="true" next="b"/></steps></tutorial><tutorial id="u"><steps><step id="b" confirm="true"/></steps></tutorial>)"),
                      "next 'b'");
    }

    TEST(TutorialLibraryTest, AStepHasAWayToBeDone) {
        ExpectRefused(OneTutorial(R"(<step id="a" startEvent="TutorialTestClaimed"/>)"), "nothing ends the step");
    }

    TEST(TutorialLibraryTest, AnEventIsOneThatCanBeSubscribedByName) {
        ExpectRefused(OneTutorial(R"(<step id="a" doneEvent="TutorialTestMissing"/>)"), "TutorialTestMissing");
        ExpectRefused(OneTutorial(R"(<step id="a" confirm="true" startEvent="TutorialTestView"/>)"), "startEvent");
    }

    TEST(TutorialLibraryTest, ASituationWithAnArgumentHasAName) {
        ExpectRefused(OneTutorial(R"(<step id="a" confirm="true"><situation argument="hand"/></step>)"), "step 'a': the situation has an argument and no name");
    }

    TEST(TutorialLibraryTest, EveryProblemIsReported) {
        const auto loaded = ReadTutorialXml(OneTutorial(R"(<step id="a"/><step id="b" confirm="true" next="c"/>)"));
        ASSERT_FALSE(loaded.has_value());
        EXPECT_EQ(loaded.error().size(), 2u) << JoinTutorialProblems(loaded.error()).c_str();
    }

    TEST(TutorialLibraryTest, AConfigThatIsNotThereIsRefused) {
        EngineEnvironment::EnsureCoreServices();
        const auto loaded = LoadTutorialLibrary("NoSuchTutorials");
        ASSERT_FALSE(loaded.has_value());
        EXPECT_NE(JoinTutorialProblems(loaded.error()).find("NoSuchTutorials"), String::npos);
    }

}  // namespace BECore::Tests
