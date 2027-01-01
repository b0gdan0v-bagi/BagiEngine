// The dimension check of a formula (Values/Units/UnitCheck): each rule on a formula it takes and one it refuses, with the column

#include <BECore/Values/Programs/ExprParser.h>
#include <BECore/Values/Units/UnitCheck.h>
#include <BECore/Values/Units/UnitText.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/ScratchScopeFixture.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using UnitCheckTest = ScratchScopeFixture;

    namespace {

        struct NamedUnit {
            StringView name;
            StringView unit;
        };

        constexpr NamedUnit kNames[] = {
            {"force", "N"}, {"d", "mm"}, {"lead", "mm"}, {"area", "mm^2"}, {"stress", "MPa"}, {"toughness", "MPa*m^0.5"}, {"mu", ""}, {"halfAngle", "deg"}, {"pi", ""},
        };

        std::expected<Dimension, ProgramError> Check(StringView formula) {
            const ExprAst ast = Require(ParseExpression(formula));
            return CheckDimensions(ast, [](StringView name) -> Optional<Dimension> {
                for (const NamedUnit& named : kNames) {
                    if (named.name == name) {
                        return Require(ParseUnit(named.unit)).dimension;
                    }
                }
                return std::nullopt;
            });
        }

        struct Taken {
            StringView formula;
            /// A unit of the dimension the result has
            StringView unit;
        };

        struct Refused {
            StringView formula;
            uint32_t column = 0;
            StringView says;
        };

        void ExpectTaken(Span<const Taken> rows) {
            for (const Taken& row : rows) {
                SCOPED_TRACE(String{row.formula}.c_str());
                const std::expected<Dimension, ProgramError> result = Check(row.formula);
                ASSERT_TRUE(result.has_value()) << result.error().message.c_str();
                EXPECT_EQ(*result, Require(ParseUnit(row.unit)).dimension) << DimensionText(*result).c_str();
            }
        }

        void ExpectRefused(Span<const Refused> rows) {
            for (const Refused& row : rows) {
                SCOPED_TRACE(String{row.formula}.c_str());
                const std::expected<Dimension, ProgramError> result = Check(row.formula);
                ASSERT_FALSE(result.has_value());
                EXPECT_EQ(result.error().column, row.column) << result.error().message.c_str();
                EXPECT_NE(StringView{result.error().message}.find(row.says), StringView::npos) << result.error().message.c_str();
            }
        }

    }  // namespace

    TEST_F(UnitCheckTest, TheTorqueOfAScrewIsAForceTimesALength) {
        const Taken rows[] = {
            {"force * d / 2 * tan(atan(lead / (pi * d)) + atan(mu / cos(halfAngle)))", "N*m"},
            {"stress * sqrt(pi * d)", "MPa*m^0.5"},
        };
        ExpectTaken(rows);
    }

    TEST_F(UnitCheckTest, SumsAndComparisonsNeedOneUnit) {
        const Taken taken[] = {
            {"force - force", "N"}, {"-force + force", "N"}, {"force * d", "N*m"}, {"force / area", "Pa"}, {"1 / d", "m^-1"}, {"d < lead && !(d == lead)", ""}, {"d > lead || false", ""},
        };
        ExpectTaken(taken);
        const Refused refused[] = {
            {"force - d", 7, "'-' needs one unit, found N and m"},
            {"force + 1", 7, "found N and no unit"},
            {"force > d", 7, "'>'"},
            {"d && true", 1, "'&&' takes a value with no unit"},
            {"!d", 2, "'!'"},
        };
        ExpectRefused(refused);
    }

    TEST_F(UnitCheckTest, AWrittenZeroAgreesWithAnyUnit) {
        const Taken taken[] = {
            {"force + 0", "N"}, {"0.0 - d", "m"}, {"-0 + force", "N"}, {"force >= 0", ""}, {"max(0, 0) + force", "N"}, {"clamp(d, 0, lead)", "m"}, {"select(d > 0, force, 0)", "N"},
        };
        ExpectTaken(taken);
        const Refused refused[] = {
            {"0 * force + d", 11, "found N and m"},
            {"lerp(d, 0, mu)", 9, "'lerp'"},
            {"atan2(0, d)", 10, "'atan2'"},
        };
        ExpectRefused(refused);
    }

    TEST_F(UnitCheckTest, TheFunctionsThatKeepAUnitNeedOne) {
        const Taken taken[] = {
            {"min(d, lead)", "m"},
            {"abs(-force)", "N"},
            {"select(d > lead, force, force)", "N"},
            {"lerp(d, lead, mu)", "m"},
        };
        ExpectTaken(taken);
        const Refused refused[] = {
            {"max(d, force)", 8, "'max' needs one unit, found m and N"},
            {"clamp(d, 0, force)", 13, "'clamp'"},
            {"select(d > lead, force, d)", 25, "'select'"},
            {"select(d, force, force)", 8, "condition"},
            {"lerp(d, force, mu)", 9, "'lerp'"},
            {"lerp(d, lead, d)", 15, "weight"},
        };
        ExpectRefused(refused);
    }

    TEST_F(UnitCheckTest, SquareRootsAndPowersStayInHalfPowers) {
        const Taken taken[] = {
            {"sqrt(area)", "m"}, {"sqrt(d)", "m^0.5"}, {"pow(d, 2)", "m^2"}, {"pow(d, -2)", "m^-2"}, {"pow(d, --1.5)", "m^1.5"}, {"pow(area, 0.5)", "m"}, {"pow(2, mu)", ""},
        };
        ExpectTaken(taken);
        const Refused refused[] = {
            {"sqrt(sqrt(d))", 1, "quarter"},
            {"pow(2, d)", 8, "exponent"},
            {"pow(d, mu)", 8, "written as the exponent"},
            {"pow(d, 1 + 1)", 10, "written as the exponent"},
            {"pow(d, 0.3)", 8, "not whole or half"},
            {"pow(pow(d, 32), 2)", 17, "out of range"},
        };
        ExpectRefused(refused);
    }

    TEST_F(UnitCheckTest, SeriesAndRoundingTakeNoUnit) {
        const Taken taken[] = {
            {"exp(mu) + log(mu) + log10(mu) + sin(halfAngle) + cos(pi) + tan(mu) + asin(mu) + acos(mu) + atan(d / lead)", ""},
            {"atan2(lead, d)", ""},
            {"floor(d / lead) + ceil(mu) + round(mu) + double(mu)", ""},
        };
        ExpectTaken(taken);
        const Refused refused[] = {
            {"exp(d)", 5, "'exp'"},     {"log(d)", 5, "'log'"},   {"log10(d)", 7, "'log10'"}, {"sin(d)", 5, "'sin'"},   {"cos(d)", 5, "'cos'"},
            {"tan(d)", 5, "'tan'"},     {"asin(d)", 6, "'asin'"}, {"acos(d)", 6, "'acos'"},   {"atan(d)", 6, "'atan'"}, {"atan2(lead, force)", 13, "'atan2'"},
            {"floor(d)", 7, "'floor'"}, {"ceil(d)", 6, "'ceil'"}, {"round(d)", 7, "'round'"}, {"int(d)", 5, "'int'"},   {"double(force)", 8, "'double'"},
        };
        ExpectRefused(refused);
    }

    TEST_F(UnitCheckTest, AConstructWithNoRuleIsRefusedByName) {
        const Refused refused[] = {
            {"vec2(d, d)", 1, "'vec2'"},
            {"d + dot(d, d)", 5, "'dot'"},
            {"size(parts)", 1, "'size'"},
            {"sum(parts, p, p)", 1, "'sum'"},
            {"min(d, lead, d)", 1, "'min' takes 2 arguments"},
            {"at(0, d, lead)", 1, "'at'"},
            {"ByLevel('Thread', 1)", 1, "'ByLevel'"},
            {"caster.roll(d)", 1, "'caster.roll'"},
            {"'a' == 'b'", 1, "text"},
            {"sqrt(area).x", 11, "'.x'"},
            {"d[0]", 2, "'[]'"},
            {"d % lead", 3, "'%'"},
            {"force * speed", 9, "unknown name 'speed'"},
        };
        ExpectRefused(refused);
    }

}  // namespace BECore::Tests
