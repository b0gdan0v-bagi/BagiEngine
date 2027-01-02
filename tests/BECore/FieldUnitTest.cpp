// The units of a field formula (Values/Programs/Blocks with Units/UnitCheck): energies it takes and disagreements it refuses, with the column

#include <BECore/Values/Programs/Blocks/FieldCompiler.h>
#include <BECore/Values/Units/UnitText.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        [[nodiscard]] Dimension UnitOf(StringView unit) {
            return Require(ParseUnit(unit)).dimension;
        }

        [[nodiscard]] std::expected<FieldProgram, ProgramError> CompileIn(StringView text, Optional<StringView> unit, FieldShape shape = FieldShape::Scalar) {
            const FieldVariable variables[] = {{"m", FieldShape::Vector},
                                               {"u", FieldShape::Vector},
                                               {"K1", FieldShape::Scalar, UnitOf("J/m^3")},
                                               {"A", FieldShape::Scalar, UnitOf("J/m")},
                                               {"H", FieldShape::Vector, UnitOf("A/m")},
                                               {"e", FieldShape::SymTensor},
                                               {"B1", FieldShape::Scalar, UnitOf("Pa")}};
            const FieldOperator operators[] = {{"grad", "m", FieldShape::Matrix, UnitOf("m^-1")}, {"stress", "", FieldShape::SymTensor, UnitOf("Pa")}};
            const CompileConstant constants[] = {{"half", 0.5}};
            const FieldLanguage language{.variables = variables, .operators = operators, .constants = constants};
            Optional<Dimension> dimension;
            if (unit) {
                dimension = UnitOf(*unit);
            }
            return CompileField(language, {.text = text, .result = shape, .dimension = dimension});
        }

        struct Taken {
            StringView formula;
            StringView unit;
            FieldShape shape = FieldShape::Scalar;
        };

        struct Refused {
            StringView formula;
            uint32_t column = 0;
            StringView says;
        };

    }  // namespace

    TEST(FieldUnitTest, TheEnergiesOfAFieldHaveTheUnitOfAnEnergyDensity) {
        const Taken rows[] = {
            {"-K1 * pow(dot(m, u), 2)", "J/m^3"},
            {"A * ddot(grad(m), grad(m))", "J/m^3"},
            {"B1 * (m.x * m.x * e.xx + trace(e)) + half * ddot(stress(), e)", "J/m^3"},
            {"A * pow(length(cross(m, grad(m).xx * m)), 2) * pi", "J/m^3"},
            {"vec3(H.x, 0, (2 * H).z)", "A/m", FieldShape::Vector},
            {"H.y + length(H) * normalize(H).x", "A/m"},
            {"select(m.x > 0, K1, 0)", "J/m^3"},
            {"0", "J/m^3"},
        };
        for (const Taken& row : rows) {
            const std::expected<FieldProgram, ProgramError> program = CompileIn(row.formula, row.unit, row.shape);
            EXPECT_TRUE(program.has_value()) << row.formula.data() << ": " << program.error().message.data();
        }
    }

    TEST(FieldUnitTest, UnitsThatDisagreeAreRefusedAtTheirPlace) {
        const Refused rows[] = {
            {"K1 + A", 4, "one unit"},
            {"-K1 * pow(dot(m, u), 2) + A * ddot(e, e)", 25, "one unit"},
            {"length(vec3(K1, A, 0))", 17, "'vec3' needs one unit"},
            {"exp(K1)", 5, "no unit"},
            {"select(H.x > K1, K1, 0)", 12, "one unit"},
            {"A * ddot(grad(m), grad(m)) * m.x + H.x", 34, "one unit"},
            // The whole formula gives another unit than was asked
            {"A * dot(m, u)", 0, "has to give"},
        };
        for (const Refused& row : rows) {
            const std::expected<FieldProgram, ProgramError> program = CompileIn(row.formula, "J/m^3");
            ASSERT_FALSE(program.has_value()) << row.formula.data();
            EXPECT_EQ(program.error().column, row.column) << row.formula.data() << ": " << program.error().message.data();
            EXPECT_NE(StringView(program.error().message).find(row.says), StringView::npos) << program.error().message.data();
        }
    }

    TEST(FieldUnitTest, WithoutARequestedUnitNothingIsChecked) {
        EXPECT_TRUE(CompileIn("K1 + A", std::nullopt).has_value());
    }

}  // namespace BECore::Tests
