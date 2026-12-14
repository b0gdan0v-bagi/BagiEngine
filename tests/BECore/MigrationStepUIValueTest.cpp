#include <BECore/UI/UIColor.h>
#include <BECore/UI/UISwitchComponent.h>
#include <Common/MigrationFixtures.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

/// The step from version 3: a `UIToggle` and a `UISlider` become composed elements
namespace BECore::Tests {

    using namespace MigrationTwin;

    namespace {

        constexpr uint32_t kFromVersion = 3;

        Path Fixtures() {
            return FixtureFolder("ui_value");
        }

        StepRun Apply(StringView source) {
            return RunStep(kFromVersion, source);
        }

        String Fixture(StringView file) {
            return ReadFile(Fixtures() / String(file));
        }

        /// A file with one toggle that has @p attributes
        StepRun ApplyToggle(StringView attributes) {
            return Apply(Format("<node><element type=\"UIToggle\" name=\"T\" {}/></node>", attributes));
        }

        /// (`trackColor`, `thumbColor`) the step writes into the switch of a toggle with @p attributes, empty where it writes none
        Pair<String, String> SwitchColorsOf(StringView attributes) {
            const StepRun run = ApplyToggle(attributes);
            EXPECT_TRUE(run.failures.empty()) << String(attributes).c_str();
            const Vector<String> track = ValuesWhere(run.text, "type", "UISwitchComponent", "trackColor");
            const Vector<String> thumb = ValuesWhere(run.text, "type", "UISwitchComponent", "thumbColor");
            return {At(track, 0), At(thumb, 0)};
        }

        uint32_t LatestVersion() {
            return static_cast<uint32_t>(1 + Migrate::EngineMigrationSteps().size());
        }

    }  // namespace

    TEST(MigrationStepUIValueTest, EveryFixtureCaseIsThere) {
        const Vector<String> pairs = CaseNames(Fixtures());
        for (const char* name :
             {"toggle_plain", "toggle_options", "toggle_literal_color", "toggle_token_color", "slider_full", "slider_disabled", "beside_a_set", "mahjong_declare", "already_composed"}) {
            EXPECT_TRUE(eastl::find(pairs.begin(), pairs.end(), String(name)) != pairs.end()) << name;
        }
        const Vector<String> refused = {"fail_slider_children", "fail_slider_variant_bind",        "fail_toggle_children",    "fail_toggle_components", "fail_toggle_interactive_off",
                                        "fail_toggle_layout",   "fail_toggle_token_without_track", "fail_toggle_variant_text"};
        EXPECT_EQ(RefusalNames(Fixtures()), refused);
    }

    TEST(MigrationStepUIValueTest, TheFixturesComeOutByteForByte) {
        ExpectStepFixtures(kFromVersion, Fixtures());
    }

    TEST(MigrationStepUIValueTest, EveryToggleAndSliderIsRewrittenWithANoteEach) {
        for (const String& name : CaseNames(Fixtures())) {
            SCOPED_TRACE(name.c_str());
            const StepRun run = Apply(ReadFile(Fixtures() / Format("{}.before.xml", name)));
            EXPECT_TRUE(ValuesWhere(run.text, "type", "UIToggle", "name").empty());
            EXPECT_TRUE(ValuesWhere(run.text, "type", "UISlider", "name").empty());
        }
        EXPECT_EQ(Apply(Fixture("toggle_literal_color.before.xml")).notes.size(), 5u);
        EXPECT_TRUE(Apply(Fixture("already_composed.before.xml")).notes.empty());
        const StepRun beside = Apply(Fixture("beside_a_set.before.xml"));
        EXPECT_TRUE(beside.failures.empty());
        EXPECT_EQ(beside.notes.size(), 2u);
        EXPECT_NE(beside.text.find("<set element=\"Sound\" height=\"68\" width=\"300\" />"), String::npos);
    }

    TEST(MigrationStepUIValueTest, ANamedToggleHasNamedChildrenAndAnUnnamedOneUnnamed) {
        const StepRun run = Apply(Fixture("toggle_plain.before.xml"));
        const Vector<String> names = {"Sound", "SoundCaption", "SoundSwitch", "", "", ""};
        EXPECT_EQ(ValuesWhere(run.text, "type", "UIElement", "name"), names);
        // The name is written as the file writes it, so it stays well-formed
        const StepRun amp = Apply("<node><element type=\"UIToggle\" name=\"A&amp;B\"/></node>");
        EXPECT_NE(amp.text.find("name=\"A&amp;BSwitch\""), String::npos) << amp.text.c_str();
    }

    TEST(MigrationStepUIValueTest, DisabledGoesToTheClickerAndASliderKeepsItsPlateStill) {
        const StepRun run = Apply(Fixture("slider_disabled.before.xml"));
        const Vector<String> stateLooks = {"false", ""};
        const Vector<String> disabled = {"true", "1"};
        EXPECT_EQ(ValuesWhere(run.text, "type", "UIInputClicker", "stateLook"), stateLooks);
        EXPECT_EQ(ValuesWhere(run.text, "type", "UIInputClicker", "disabled"), disabled);
    }

    TEST(MigrationStepUIValueTest, AColourInEveryFormTheClassReadGivesTheThumb) {
        const Pair<const char*, const char*> forms[] = {
            {"1,2,3,4", "1,2,3,4"}, {" 1 , 2 ,3,4 ", "1,2,3,4"}, {"001,2,3,4", "1,2,3,4"}, {"#102030", "16,32,48,255"}, {"#10203040", "16,32,48,64"},
        };
        for (const auto& [written, thumb] : forms) {
            EXPECT_EQ(SwitchColorsOf(Format("textColor=\"{}\"", written)).second, thumb) << written;
        }
        EXPECT_EQ(SwitchColorsOf("textColor=\"@text\" trackColor=\"@muted\"").second, "@text");
        for (const char* written : {"1,2,3", "1,2,3,4,5", "1,2,3,256", "1,,3,4", "+1,2,3,4", "#12345", "#1020304G", "red", "@"}) {
            const StepRun run = ApplyToggle(Format("textColor=\"{}\" trackColor=\"1,2,3,4\"", written));
            ASSERT_EQ(run.failures.size(), 1u) << written;
            EXPECT_NE(run.failures[0].text.find("is not a colour"), String::npos) << run.failures[0].text.c_str();
        }
    }

    TEST(MigrationStepUIValueTest, TheDerivedTrackIsCutAsWithAlphaCutsAtTheOffTrackAlphaOfTheSwitch) {
        // 100 is where single and double precision part: 35 in the one, 34.999... in the other
        for (const int alpha : {255, 128, 100, 1, 0}) {
            const Color text{10, 20, 30, static_cast<unsigned char>(alpha)};
            const Color track = WithAlpha(text, UISwitchComponent::kOffTrackAlpha);
            EXPECT_EQ(SwitchColorsOf(Format("textColor=\"10,20,30,{}\"", alpha)).first, Format("10,20,30,{}", static_cast<int>(track.a))) << alpha;
        }
        const Vector<String> tracks = ValuesWhere(Apply(Fixture("toggle_literal_color.before.xml")).text, "type", "UISwitchComponent", "trackColor");
        const Vector<String> expected = {"190,196,190,89", "32,64,96,44", "", "1,2,3,255", "10,20,30,89"};
        EXPECT_EQ(tracks, expected);
    }

    TEST(MigrationStepUIValueTest, TheRowAndTheSwitchHaveTheNumbersOfTheSwitchComponent) {
        const StepRun run = ApplyToggle("height=\"56\"");
        const Vector<String> spacing = {Format("{}", static_cast<int>(UISwitchComponent::kCaptionGap))};
        const Vector<String> aspect = {Format("{}", UISwitchComponent::kAreaAspect)};
        EXPECT_EQ(ValuesWhere(run.text, "name", "T", "spacing"), spacing);
        EXPECT_EQ(ValuesWhere(run.text, "name", "TSwitch", "aspectRatio"), aspect);
        // The migrated switch draws what `UIToggle` drew in a row of 56: a track of half the height, twice as wide, the thumb 3 inside it, at the left edge of its element
        const UISwitchComponent::Parts parts = UISwitchComponent::GetParts({0.0f, 0.0f, 56.0f * UISwitchComponent::kAreaAspect, 56.0f});
        EXPECT_FLOAT_EQ(parts.track.x, 0.0f);
        EXPECT_FLOAT_EQ(parts.track.w, 56.0f);
        EXPECT_FLOAT_EQ(parts.track.h, 28.0f);
        EXPECT_FLOAT_EQ(parts.thumbOff.w, 22.0f);
    }

    TEST(MigrationStepUIValueTest, ARefusalNamesTheElementAndItsLine) {
        struct Refusal {
            const char* name;
            Vector<const char*> parts;
        };
        const Refusal refusals[] = {
            {"fail_toggle_components", {"toggle \"Mixed\"", "<components> already"}},     {"fail_toggle_children", {"toggle \"Parent\"", "<children>"}},
            {"fail_toggle_layout", {"toggle \"Padded\"", "spacing, padding", "stack"}},   {"fail_toggle_interactive_off", {"toggle \"Quiet\"", "interactive=\"false\""}},
            {"fail_toggle_variant_text", {"toggle \"Sound\"", "variant sets text"}},      {"fail_toggle_token_without_track", {"toggle \"Themed\"", "theme token", "give a trackColor"}},
            {"fail_slider_variant_bind", {"slider \"Volume\"", "variant sets maxValue"}}, {"fail_slider_children", {"slider \"Volume\"", "<children>"}},
        };
        for (const Refusal& refusal : refusals) {
            SCOPED_TRACE(refusal.name);
            const String before = Fixture(Format("{}.before.xml", refusal.name));
            const StepRun run = Apply(before);
            ASSERT_EQ(run.failures.size(), 1u);
            for (const char* part : refusal.parts) {
                EXPECT_NE(run.failures[0].text.find(part), String::npos) << run.failures[0].text.c_str();
            }
            const String line = LineOf(before, run.failures[0].line);
            EXPECT_TRUE(line.find("type=\"UIToggle\"") != String::npos || line.find("type=\"UISlider\"") != String::npos) << line.c_str();
        }
    }

    TEST(MigrationStepUIValueTest, AFileAtVersion1GoesThroughStepsOneToThreeInOrder) {
        String source = ReadFile(FixtureFolder("ui_button") / "mahjong_setup.before.xml");
        const StringView marker = "<children>";
        const size_t at = source.find(marker.data(), 0, marker.size());
        ASSERT_NE(at, String::npos);
        source.insert(at + marker.size(), "\n<element type=\"UIToggle\" name=\"Sound\" bind=\"a\" action=\"A\" text=\"Sound\" />");

        const Migrate::MigrationFileResult migrated = ProcessWithEngineSteps(source);
        ASSERT_TRUE(migrated.Ok());
        for (uint32_t from = 1; from <= kFromVersion; ++from) {
            EXPECT_EQ(At(migrated.applied, from - 1).step.fromVersion, from);
        }
        EXPECT_EQ(At(migrated.applied, kFromVersion - 1).notes.size(), 1u);
        const String text = Require(migrated.after);
        EXPECT_NE(text.find(Format(" contentVersion=\"{}\"", LatestVersion())), String::npos) << text.c_str();
        EXPECT_TRUE(ValuesWhere(text, "type", "UIToggle", "name").empty());
        EXPECT_TRUE(ValuesWhere(text, "type", "UIButton", "name").empty());
    }

    TEST(MigrationStepUIValueTest, AFileStampedThreeStartsAtThisStepAndOneWithNothingToRewriteOnlyGetsTheStamp) {
        const Migrate::MigrationFileResult plain = ProcessWithEngineSteps(Fixture("toggle_plain.before.xml"));
        ASSERT_TRUE(plain.Ok());
        EXPECT_EQ(At(plain.applied, 0).step.fromVersion, kFromVersion);
        EXPECT_EQ(At(plain.applied, 0).notes.size(), 2u);
        EXPECT_FALSE(ProcessWithEngineSteps(Require(plain.after)).after.has_value());

        String composed = Fixture("already_composed.after.xml");
        const Migrate::MigrationFileResult stamped = ProcessWithEngineSteps(composed);
        ASSERT_TRUE(stamped.Ok());
        const StringView old = "contentVersion=\"3\"";
        const size_t at = composed.find(old.data(), 0, old.size());
        ASSERT_NE(at, String::npos);
        composed.replace(at, old.size(), Format("contentVersion=\"{}\"", LatestVersion()));
        EXPECT_STREQ(Require(stamped.after).c_str(), composed.c_str());
    }

}  // namespace BECore::Tests
