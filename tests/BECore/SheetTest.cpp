#include <BECore/Values/Programs/Program.h>
#include <BECore/Values/Sheet/SheetEvaluate.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TestText.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        SheetInput In(StringView name, double value, StringView unit = {}) {
            SheetInput input;
            input.name = String(name);
            input.value = value;
            input.unit = String(unit);
            return input;
        }

        SheetFormula Calc(StringView name, StringView expr, StringView unit = {}) {
            SheetFormula formula;
            formula.name = String(name);
            formula.expr = String(expr);
            formula.unit = String(unit);
            return formula;
        }

        /// The screw of a press: the torque that gives the force
        SheetDocument Screw(double force) {
            SheetDocument sheet;
            sheet.inputs = {In("force", force, "kN"), In("d", 10.5, "mm"), In("lead", 3, "mm"), In("mu", 0.12), In("halfAngle", 15, "deg")};
            SheetFormula torque = Calc("torque", "force * d / 2 * tan(atan(lead / (pi * d)) + atan(mu / cos(halfAngle)))", "N*m");
            torque.max = "11";
            sheet.formulas = {torque};
            return sheet;
        }

        Vector<SheetRow> Values(const SheetDocument& sheet) {
            auto result = EvaluateSheet(sheet);
            if (!result.has_value()) {
                for (const SheetError& error : result.error()) {
                    ADD_FAILURE() << error.text.c_str();
                }
                return {};
            }
            return std::move(*result);
        }

        const SheetRow& Row(const Vector<SheetRow>& rows, StringView name) {
            for (const SheetRow& row : rows) {
                if (StringView(row.name) == name) {
                    return row;
                }
            }
            static const SheetRow kMissing;
            ADD_FAILURE() << "no row " << String(name).c_str();
            return kMissing;
        }

        /// Expects the sheet to be refused with exactly the errors that contain @p parts, one part per error and in order
        void ExpectErrors(const SheetDocument& sheet, std::initializer_list<StringView> parts) {
            const auto result = EvaluateSheet(sheet);
            ASSERT_FALSE(result.has_value());
            String all;
            for (const SheetError& error : result.error()) {
                all += error.text;
                all += "\n";
            }
            ASSERT_EQ(result.error().size(), parts.size()) << all.c_str();
            size_t i = 0;
            for (const StringView part : parts) {
                EXPECT_TRUE(Contains(result.error()[i].text, part)) << result.error()[i].text.c_str() << "\nhas no: " << String(part).c_str();
                ++i;
            }
        }

    }  // namespace

    TEST(SheetTest, TheScrewTorqueOfThePressFollowsTheForce) {
        const size_t programs = ProgramPool::Count();
        const Vector<SheetRow> light = Values(Screw(1));
        EXPECT_NEAR(Row(light, "torque").value, 1.1426, 5e-5);
        const Vector<SheetRow> heavy = Values(Screw(6));
        const SheetRow& torque = Row(heavy, "torque");
        EXPECT_NEAR(torque.value, 6.856, 5e-4);
        const SheetLimit& max = Require(torque.max);
        EXPECT_TRUE(max.ok);
        EXPECT_NEAR(max.margin, 11.0 - 6.856, 5e-4);
        EXPECT_NEAR(Require(max.factor), 11.0 / 6.856, 5e-4);
        EXPECT_EQ(ProgramPool::Count(), programs);
    }

    TEST(SheetTest, UnitsOfTheInputsAreConvertedAndAValueIsReadInTheUnitOfItsRow) {
        SheetDocument sheet;
        sheet.inputs = {In("perimeter", 23, "mm"), In("thickness", 0.4, "mm"), In("strength", 230, "MPa"), In("load", 6600, "N"), In("area", 40, "mm^2")};
        sheet.formulas = {Calc("punch", "perimeter * thickness * strength", "N"), Calc("stress", "load / area", "MPa"), Calc("punchInKn", "punch", "kN")};
        sheet.formulas[1].max = "355";
        const Vector<SheetRow> rows = Values(sheet);
        EXPECT_NEAR(Row(rows, "punch").value, 2116.0, 1e-9);
        EXPECT_NEAR(Row(rows, "punchInKn").value, 2.116, 1e-12);
        EXPECT_NEAR(Row(rows, "stress").value, 165.0, 1e-9);
        EXPECT_NEAR(Require(Require(Row(rows, "stress").max).factor), 2.15, 5e-3);
        // An input is given back as written, not converted there and back
        EXPECT_EQ(Row(rows, "thickness").value, 0.4);
    }

    TEST(SheetTest, AFormulaReadsAnyRowAndTheRowsStayInDocumentOrder) {
        SheetDocument sheet;
        sheet.formulas = {Calc("total", "double(2) * sub + base", "m"), Calc("sub", "base / 2", "m")};
        sheet.inputs = {In("base", 4, "m")};
        const Vector<SheetRow> rows = Values(sheet);
        ASSERT_EQ(rows.size(), 3U);
        EXPECT_EQ(rows[0].name, "base");
        EXPECT_EQ(rows[1].name, "total");
        EXPECT_EQ(rows[2].name, "sub");
        EXPECT_EQ(rows[1].value, 8.0);
        EXPECT_EQ(rows[1].expr, "double(2) * sub + base");
    }

    TEST(SheetTest, ALiteralFormulaIsADoubleAndPiIsDefined) {
        SheetDocument sheet;
        sheet.formulas = {Calc("half", "1 / 2"), Calc("turn", "2 * pi")};
        const Vector<SheetRow> rows = Values(sheet);
        EXPECT_EQ(Row(rows, "half").value, 0.5);
        EXPECT_NEAR(Row(rows, "turn").value, 6.283185307, 1e-9);
    }

    TEST(SheetTest, ABrokenLimitIsAnAnswerAndNotAnError) {
        SheetDocument sheet;
        sheet.inputs = {In("mu", 0.4), In("offset", -2, "m")};
        sheet.inputs[0].min = "0.05";
        sheet.inputs[0].max = "0.3";
        sheet.inputs[1].max = "0";
        sheet.inputs[1].min = "-2";
        const Vector<SheetRow> rows = Values(sheet);
        const SheetRow& mu = Row(rows, "mu");
        EXPECT_FALSE(Require(mu.max).ok);
        EXPECT_NEAR(Require(mu.max).margin, -0.1, 1e-12);
        EXPECT_NEAR(Require(Require(mu.max).factor), 0.75, 1e-12);
        EXPECT_TRUE(Require(mu.min).ok);
        EXPECT_NEAR(Require(mu.min).margin, 0.35, 1e-12);
        EXPECT_NEAR(Require(Require(mu.min).factor), 8.0, 1e-12);
        // A factor of numbers that are not both positive would mean nothing; a value at its bound is inside
        const SheetRow& offset = Row(rows, "offset");
        EXPECT_FALSE(Require(offset.max).factor.has_value());
        EXPECT_FALSE(Require(offset.min).factor.has_value());
        EXPECT_TRUE(Require(offset.min).ok);
    }

    TEST(SheetTest, ALimitIsAFormulaOfTheDimensionOfItsRowReadInTheRowsUnit) {
        SheetDocument sheet;
        sheet.inputs = {In("yield", 355, "MPa"), In("stress", 200000, "kPa")};
        sheet.inputs[1].max = "yield / 2";
        const Vector<SheetRow> rows = Values(sheet);
        const SheetLimit& max = Require(Row(rows, "stress").max);
        EXPECT_NEAR(max.bound, 177500.0, 1e-6);
        EXPECT_FALSE(max.ok);
        EXPECT_NEAR(max.margin, -22500.0, 1e-6);
    }

    TEST(SheetTest, AUnitThatDoesNotAgreeIsAnErrorAtItsColumn) {
        SheetDocument sheet = Screw(1);
        sheet.formulas[0].expr = "force + d";
        sheet.formulas[0].max = "force";
        ExpectErrors(sheet, {"formula 'torque', column 7: ", "formula 'torque', max, column 1: the formula gives "});

        SheetDocument result;
        result.inputs = {In("force", 1, "N"), In("d", 1, "m")};
        result.formulas = {Calc("torque", "force * d", "N"), Calc("bare", "force")};
        ExpectErrors(result, {"formula 'torque', column 7: the formula gives N*m, but the unit of the row is 'N'", "formula 'bare', column 1: the formula gives N, but the row has no unit"});
    }

    TEST(SheetTest, EveryErrorIsListedAndAnErrorIsNotRepeatedByItsReaders) {
        SheetDocument sheet;
        sheet.inputs = {In("force", 1, "kgf"), In("d", 2, "mm")};
        sheet.formulas = {Calc("torque", "force * d", "N*m"), Calc("twice", "torque * 2", "N*m"), Calc("typo", "forse * 2"), Calc("over", "1 / (d - d)", "m^-1")};
        sheet.formulas[3].digits = 0;
        ExpectErrors(sheet, {"input 'force', unit 'kgf', column 1: ", "formula 'over': digits is 0", "formula 'typo', column 1: unknown name 'forse', did you mean 'force'?",
                             "formula 'over': the value is not a finite number"});
    }

    TEST(SheetTest, ACycleIsSpelledOnce) {
        SheetDocument sheet;
        sheet.formulas = {Calc("a", "b + 1"), Calc("b", "c * 2"), Calc("c", "a")};
        ExpectErrors(sheet, {"formula 'a': the formulas make a cycle: a -> b -> c -> a"});
    }

    TEST(SheetTest, ARowNameIsOneFreeNameOfTheLanguage) {
        SheetDocument sheet;
        sheet.inputs = {In("pi", 3), In("sin", 1), In("true", 1), In("a.b", 1), In("", 1), In("x", 1), In("x", 2)};
        ExpectErrors(sheet, {"input 'pi': 'pi' cannot name a row", "'sin' is a function", "it is a literal", "'a.b' cannot name a row", "input #5: a row needs a name", "there is a row 'x' already"});
    }

    TEST(SheetTest, AFormulaThatIsNoNumberIsRefused) {
        SheetDocument sheet;
        sheet.inputs = {In("x", 1)};
        sheet.formulas = {Calc("flag", "x > 0")};
        ExpectErrors(sheet, {"formula 'flag', column 3: the formula is a bool, but a value of double is asked for"});
    }

    TEST(SheetTest, ASheetHasABoundedNumberOfRows) {
        SheetDocument sheet;
        for (size_t i = 0; i < SheetLimits::kMaxRows; ++i) {
            sheet.inputs.push_back(In(Format("r{}", i), 1));
        }
        EXPECT_TRUE(EvaluateSheet(sheet).has_value());
        sheet.formulas.push_back(Calc("one", "r0"));
        ExpectErrors(sheet, {"at most 256"});
    }

}  // namespace BECore::Tests
