#include <BECore/Values/Sheet/SheetReport.h>
#include <Common/Require.h>
#include <Common/SheetSamples.h>
#include <Common/TestText.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class SheetReportTest : public ::testing::Test {
        protected:
            String Filled(StringView text, SheetReportFormat format) const {
                auto result = FillSheetReport(text, format, Span<const LoadedSheet>(_sheets.data(), _sheets.size()));
                if (!result.has_value()) {
                    ADD_FAILURE() << result.error().front().c_str();
                    return {};
                }
                return std::move(*result);
            }

            Vector<String> Problems(StringView text) const {
                const auto result = FillSheetReport(text, SheetReportFormat::Markdown, Span<const LoadedSheet>(_sheets.data(), _sheets.size()));
                return result.has_value() ? Vector<String>{} : result.error();
            }

            static Vector<LoadedSheet> Sheets() {
                SheetDocument screw = ScrewSheet(6);
                screw.inputs.push_back(SheetInputOf("tiny", -0.0000012, "um"));
                screw.inputs.push_back(SheetInputOf("load", 2, "N/mm"));
                LoadedSheet broken{.name = "Broken"_intern, .errors = {{"formula 'x': wrong", 0}}};
                return {std::move(broken), ComputedSheet("Press"_intern, screw)};
            }

            Vector<LoadedSheet> _sheets = Sheets();
        };

    }  // namespace

    TEST_F(SheetReportTest, EveryFormOfAMarkdownReport) {
        EXPECT_EQ(Filled("{{Press.torque}} {{ Press.torque : unit }} {{Press.load:unit}} {{Press.tiny:unit}}", SheetReportFormat::Markdown), "6.856 N·m N/mm µm");
        EXPECT_EQ(Filled("{{Press.torque:max}} {{Press.torque:max.margin}} {{Press.torque:max.factor}} {{Press.tiny}}", SheetReportFormat::Markdown), "11 4.144 1.605 -1.2e-06");
        EXPECT_EQ(Filled("{{Press.force:equation}}", SheetReportFormat::Markdown), R"($$F = 6\,\mathrm{kN}$$)");
        EXPECT_TRUE(Contains(Filled("{{Press.torque:equation}}", SheetReportFormat::Markdown), R"($$M = \frac{F \cdot d}{2})"));
    }

    TEST_F(SheetReportTest, ALatexReportSetsUnitsUprightAndMinusesAndPowersInMath) {
        EXPECT_EQ(Filled("{{Press.torque:unit}} {{Press.halfAngle:unit}}", SheetReportFormat::Latex), R"(\ensuremath{\mathrm{N} \cdot \mathrm{m}} \ensuremath{{}^{\circ}})");
        EXPECT_EQ(Filled("{{Press.torque}} {{Press.tiny}}", SheetReportFormat::Latex), R"(6.856 \ensuremath{-1.2 \cdot 10^{-6}})");
        EXPECT_EQ(Filled("{{Press.d:equation}}", SheetReportFormat::Latex), "\\[\nd = 10.5\\,\\mathrm{mm}\n\\]");
    }

    TEST_F(SheetReportTest, BracesThatAreNoPlaceholderStayAsTheyAre) {
        constexpr StringView kText = R"(\frac{{a}}{b} {{ x }} {{1.5}} {{Press.}} {{Press.torque:}} {{Press.torque)";
        EXPECT_EQ(Filled(kText, SheetReportFormat::Latex), kText);
        EXPECT_EQ(Filled("{{{Press.force}}}", SheetReportFormat::Latex), "{6}");
    }

    TEST_F(SheetReportTest, EveryProblemIsNamedWithItsLineAndNothingIsFilled) {
        const Vector<String> problems = Problems("{{Pres.torque}}\n{{Broken.x}} {{Press.torqe}}\n\n{{Press.force:max}} {{Press.torque:max.size}} {{Press.torque}}");
        const Vector<String> expected = {"line 1: there is no sheet 'Pres', did you mean 'Press'?", "line 2: sheet 'Broken' has no values: formula 'x': wrong",
                                         "line 2: sheet 'Press' has no row 'torqe', did you mean 'torque'?", "line 4: row 'Press.force' has no max",
                                         "line 4: unknown form 'max.size': a form is unit, equation, max, min, max.margin, max.factor, min.margin or min.factor"};
        EXPECT_EQ(problems, expected);
    }

    TEST_F(SheetReportTest, TheProblemsAndTheReportAreBounded) {
        String text;
        for (size_t i = 0; i < SheetReportLimits::kMaxProblems + 3; ++i) {
            text += "{{None.x}}";
        }
        const Vector<String> problems = Problems(text);
        ASSERT_EQ(problems.size(), SheetReportLimits::kMaxProblems + 1);
        EXPECT_EQ(problems.back(), "3 more problems");

        String large;
        while (large.size() < SheetReportLimits::kMaxOutputBytes / 4) {
            large += "{{Press.torque:equation}}";
        }
        const Vector<String> tooLarge = Problems(large);
        ASSERT_EQ(tooLarge.size(), 1U);
        EXPECT_TRUE(Contains(tooLarge[0], "larger than")) << tooLarge[0].c_str();
    }

}  // namespace BECore::Tests
