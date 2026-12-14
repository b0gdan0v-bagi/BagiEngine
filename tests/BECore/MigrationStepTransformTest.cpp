#include <BECore/Config/ContentVersion.h>
#include <BECore/Migrate/Steps/ExactDecimal.h>
#include <Common/MigrationFixtures.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

/// The step from version 6: the box of a node goes to its RectComponent, the position of a nested node becomes relative and the rotation a quaternion. That the
/// migrated nodes have the boxes they had is ContentMigrationAfterTest's
namespace BECore::Tests {

    using namespace MigrationTwin;
    using Migrate::ExactDecimal;

    namespace {

        constexpr uint32_t kFromVersion = 6;
        constexpr const char* kPairs[] = {"has_rect", "nested", "nested_ref", "node_file", "nothing_to_move", "override", "rotation", "scene_config", "turned_ancestor"};

        Path Fixtures() {
            return FixtureFolder("transform_3d");
        }

        StepRun Apply(StringView source) {
            return RunStep(kFromVersion, source);
        }

        String Fixture(StringView file) {
            return ReadFile(Fixtures() / String(file));
        }

        /// The notes on the `before` of @p name that start with @p start
        Vector<String> NotesOf(StringView name, StringView start) {
            Vector<String> notes;
            for (const Migrate::MigrationNote& note : Apply(Fixture(Format("{}.before.xml", name))).notes) {
                if (note.text.find(start.data(), 0, start.size()) == 0) {
                    notes.push_back(note.text);
                }
            }
            return notes;
        }

        bool Contains(const String& text, StringView part) {
            return StringView(text).find(part) != StringView::npos;
        }

        /// A node with a transform of @p parent and a child with a transform of @p child
        String Nested(StringView parent, StringView child) {
            return Format("<node><components><component type=\"TransformComponent\" {}/></components><children><node><components><component type=\"TransformComponent\" {}/></components></node>"
                          "</children></node>",
                          parent, child);
        }

        /// The value of @p attribute that the step leaves in the transform of the child of Nested()
        String ChildValue(StringView parent, StringView child, StringView attribute) {
            const StepRun run = Apply(Nested(parent, child));
            EXPECT_TRUE(run.failures.empty()) << run.text.c_str();
            return At(ValuesWhere(run.text, "type", "TransformComponent", attribute), 1);
        }

        String Difference(StringView left, StringView right) {
            const Optional<ExactDecimal> a = ExactDecimal::Parse(left);
            const Optional<ExactDecimal> b = ExactDecimal::Parse(right);
            return a && b ? (*a - *b).ToPlainText() : String("refused");
        }

    }  // namespace

    TEST(MigrationStepTransformTest, TheFixturesComeOutByteForByte) {
        const Vector<String> pairs(std::begin(kPairs), std::end(kPairs));
        ASSERT_EQ(CaseNames(Fixtures()), pairs);
        for (const String& name : pairs) {
            SCOPED_TRACE(name.c_str());
            const StepRun run = Apply(Fixture(Format("{}.before.xml", name)));
            EXPECT_TRUE(run.failures.empty());
            EXPECT_STREQ(run.text.c_str(), Fixture(Format("{}.after.xml", name)).c_str());
        }
    }

    TEST(MigrationStepTransformTest, AnAfterFileHasNoBoxLeftToMove) {
        for (const char* name : kPairs) {
            SCOPED_TRACE(name);
            for (const Migrate::MigrationNote& note : Apply(Fixture(Format("{}.after.xml", name))).notes) {
                EXPECT_TRUE(Contains(note.text, "measured from") || note.text.find("<node ref=") == 0) << note.text.c_str();
            }
        }
        // Without nested nodes there is no position to take as relative a second time
        for (const char* name : {"override", "rotation"}) {
            const String after = Fixture(Format("{}.after.xml", name));
            EXPECT_STREQ(Apply(after).text.c_str(), after.c_str()) << name;
        }
    }

    TEST(MigrationStepTransformTest, AnOverrideSaysWhetherItsValuesWereIgnoredOrHaveToBeChecked) {
        const Vector<String> notes = NotesOf("override", "TransformComponent");
        ASSERT_EQ(notes.size(), 4u);
        for (size_t i = 0; i < notes.size(); ++i) {
            EXPECT_EQ(Contains(notes[i], "check the instance"), i < 2) << notes[i].c_str();
            EXPECT_EQ(Contains(notes[i], "of the override, which the engine ignored"), i >= 2) << notes[i].c_str();
        }
    }

    TEST(MigrationStepTransformTest, EveryOverrideThatPlacesOrSizesAnInstanceIsNotedForTheNodesNestedInIt) {
        const Vector<String> notes = NotesOf("override", "<node ref=");
        const char* const set[] = {"sets x, width, pivotX.", "sets width, height.", "sets y.", "sets x, height.", "sets pivotX."};
        ASSERT_EQ(notes.size(), std::size(set));
        for (size_t i = 0; i < notes.size(); ++i) {
            EXPECT_TRUE(Contains(notes[i], set[i])) << notes[i].c_str();
        }
    }

    TEST(MigrationStepTransformTest, AReferenceInsideChildrenIsNotedAsTheInlineNodeItLoadsAs) {
        const Vector<String> notes = NotesOf("nested_ref", "<node ref=");
        ASSERT_EQ(notes.size(), 4u);
        for (const String& note : notes) {
            EXPECT_TRUE(Contains(note, "inside <children>")) << note.c_str();
            EXPECT_FALSE(Contains(note, "check the instance")) << note.c_str();
        }
    }

    TEST(MigrationStepTransformTest, EveryNodeUnderATransformIsNotedAlsoOneWhoseNumbersStay) {
        size_t same = 0;
        size_t measured = 0;
        for (const String& note : NotesOf("nothing_to_move", "TransformComponent")) {
            measured += Contains(note, "measured from") ? 1 : 0;
            same += Contains(note, "the same numbers") ? 1 : 0;
        }
        EXPECT_EQ(measured, 2u);
        EXPECT_EQ(same, 2u);
    }

    TEST(MigrationStepTransformTest, AValueTheStepNeedsThatIsNoNumberRefusesTheFile) {
        const Vector<String> refused = {"refused_rotation", "refused_value"};
        ASSERT_EQ(RefusalNames(Fixtures()), refused);
        const Pair<const char*, const char*> reasons[] = {{"refused_value", "x=\"left\" is not a number"}, {"refused_rotation", "rotation=\"quarter\" is not a number"}};
        for (const auto& [name, reason] : reasons) {
            SCOPED_TRACE(name);
            const Migrate::MigrationFileResult result = ProcessWithEngineSteps(Fixture(Format("{}.before.xml", name)));
            EXPECT_FALSE(result.after.has_value());
            ASSERT_FALSE(result.failures.empty());
            EXPECT_TRUE(Contains(result.failures[0].note.text, reason)) << result.failures[0].note.text.c_str();
        }
    }

    TEST(MigrationStepTransformTest, ARotationTheEngineCannotHoldIsRefused) {
        for (const char* text : {"nan", "inf", "Infinity", "1e39", "", "1e", "0x10", "--1", "1e999999999"}) {
            const StepRun run = Apply(Format("<node name=\"N\"><components><component type=\"TransformComponent\" rotation=\"{}\"/></components></node>", text));
            EXPECT_EQ(run.failures.size(), 1u) << text;
        }
    }

    TEST(MigrationStepTransformTest, AValueNothingIsComputedFromIsNotJudged) {
        const String text = R"(<node name="N"><components><component type="TransformComponent" x="left"/><component type="RectComponent"/></components></node>)";
        const StepRun run = Apply(text);
        EXPECT_STREQ(run.text.c_str(), text.c_str());
        EXPECT_TRUE(run.failures.empty());
    }

    TEST(MigrationStepTransformTest, OnlyATransformInTheComponentsOfANodeIsMatched) {
        for (const char* text : {
                 R"(<element type="UIElement"><components><component type="TransformComponent" width="4"/></components></element>)",
                 R"(<node name="N"><component type="TransformComponent" width="4"/></node>)",
                 R"(<node name="N"><data><components><component type="TransformComponent" width="4"/></components></data></node>)",
                 R"(<node name="N"><components><component type="QuadRendererComponent" width="4"/></components></node>)",
             }) {
            const StepRun run = Apply(text);
            EXPECT_STREQ(run.text.c_str(), text);
            EXPECT_TRUE(run.notes.empty());
            EXPECT_TRUE(run.failures.empty());
        }
    }

    TEST(MigrationStepTransformTest, AValueIsMovedAsItReadsWhateverItsQuotesAndEntities) {
        const StepRun run = Apply("<node name=\"N\"><components><component type=\"TransformComponent\" width='1&amp;2'/></components></node>");
        EXPECT_TRUE(Contains(run.text, R"(<component type="RectComponent" width="1&amp;2"/>)")) << run.text.c_str();
    }

    TEST(MigrationStepTransformTest, TheRelativePositionOfAnUnturnedNodeIsADecimalDifference) {
        EXPECT_EQ(ChildValue("x=\"100.2\"", "x=\"167.5\"", "x"), "67.3");
        EXPECT_EQ(ChildValue("x=\"-0\" y=\"1e3\"", "x=\"7\" y=\"1.5E+3\"", "y"), "500");
        EXPECT_EQ(ChildValue("x=\"-0\" y=\"1e3\"", "x=\"7\" y=\"1.5E+3\"", "x"), "7");
        EXPECT_EQ(ChildValue("x=\"0.3\"", "x=\" 1_000 \"", "x"), "999.7");
        EXPECT_EQ(ChildValue("x=\"5\"", "x=\"5.000\"", "x"), "0");
        EXPECT_EQ(ChildValue("x=\"1.5e-7\"", "x=\"0\"", "x"), "-0.00000015");
        EXPECT_EQ(ChildValue("x=\"-2e30\"", "x=\"1\"", "x"), "2000000000000000000000000000000");
        const StepRun run = Apply(Nested("x=\"5\"", "x=\"left\""));
        ASSERT_EQ(run.failures.size(), 1u);
        EXPECT_TRUE(Contains(run.failures[0].text, "x=\"left\" is not a number")) << run.failures[0].text.c_str();
    }

    TEST(MigrationStepTransformTest, ADifferenceKeepsTwentyEightDigitsRoundedHalfToEven) {
        EXPECT_EQ(Difference("1", "1e-40"), "1");
        EXPECT_EQ(Difference("12345678901234567890123456789", "0.5"), "12345678901234567890123456790");
        EXPECT_EQ(Difference("10000000000000000000000000000.5", "0"), "10000000000000000000000000000");
        EXPECT_EQ(Difference("1.0000000000000000000000000005", "0"), "1");
        EXPECT_EQ(Difference("1.0000000000000000000000000015", "0"), "1.000000000000000000000000002");
        EXPECT_EQ(Difference("9999999999999999999999999999.5", "0"), "10000000000000000000000000000");
        EXPECT_EQ(Difference("-2.5", "2.5"), "-5");
        EXPECT_EQ(Difference("0", "-0"), "0");
        EXPECT_EQ(Difference("-0", "0"), "0");
    }

    TEST(MigrationStepTransformTest, APositionThroughATurnThatNoFloatHoldsIsRefused) {
        const StepRun run = Apply(Nested("rotation=\"90\"", "x=\"1e39\""));
        ASSERT_EQ(run.failures.size(), 1u);
        EXPECT_TRUE(Contains(run.failures[0].text, "too large")) << run.failures[0].text.c_str();
    }

    TEST(MigrationStepTransformTest, AFileStampedSixStartsAtThisStepAndASecondRunFindsNothing) {
        const Migrate::MigrationFileResult migrated = ProcessWithEngineSteps(Fixture("scene_config.before.xml"));
        ASSERT_TRUE(migrated.Ok());
        EXPECT_EQ(At(migrated.applied, 0).step.fromVersion, kFromVersion);
        EXPECT_EQ(At(migrated.applied, 0).notes.size(), 6u);
        String expected = Fixture("scene_config.after.xml");
        const StringView old = "contentVersion=\"6\"";
        const size_t at = expected.find(old.data(), 0, old.size());
        ASSERT_NE(at, String::npos);
        expected.replace(at, old.size(), Format("contentVersion=\"{}\"", kContentVersion));
        const String text = Require(migrated.after);
        EXPECT_STREQ(text.c_str(), expected.c_str());
        EXPECT_FALSE(ProcessWithEngineSteps(text).after.has_value());
    }

}  // namespace BECore::Tests
