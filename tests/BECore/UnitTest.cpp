// Units (Values/Units): the factor and dimension of each symbol and prefix, the powers, and every refusal with its column

#include <BECore/Values/Units/Dimension.h>
#include <BECore/Values/Units/UnitText.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>
#include <numbers>

namespace BECore::Tests {

    namespace {

        struct UnitRow {
            StringView text;
            double factor = 1.0;
            Dimension dimension;
        };

        struct RefusalRow {
            StringView text;
            uint32_t column = 0;
            StringView says;
        };

        void ExpectUnits(Span<const UnitRow> rows) {
            for (const UnitRow& row : rows) {
                SCOPED_TRACE(String{row.text}.c_str());
                const Unit unit = Require(ParseUnit(row.text));
                EXPECT_DOUBLE_EQ(unit.factor, row.factor);
                EXPECT_EQ(unit.dimension, row.dimension) << DimensionText(unit.dimension).c_str();
            }
        }

    }  // namespace

    TEST(UnitTest, SymbolsAndPrefixesGiveTheFactorToSi) {
        const UnitRow rows[] = {
            {"", 1.0, {}},
            {"m", 1.0, Dimension::Of(1)},
            {"mm", 1e-3, Dimension::Of(1)},
            {"um", 1e-6, Dimension::Of(1)},
            {"km", 1e3, Dimension::Of(1)},
            {"g", 1e-3, Dimension::Of(0, 1)},
            {"kg", 1.0, Dimension::Of(0, 1)},
            {"t", 1e3, Dimension::Of(0, 1)},
            {"ms", 1e-3, Dimension::Of(0, 0, 1)},
            {"kN", 1e3, Dimension::Of(1, 1, -2)},
            {"MPa", 1e6, Dimension::Of(-1, 1, -2)},
            {"GPa", 1e9, Dimension::Of(-1, 1, -2)},
            {"mbar", 100.0, Dimension::Of(-1, 1, -2)},
            {"mL", 1e-6, Dimension::Of(3)},
            {"kWb", 1e3, Dimension::Of(2, 1, -2, -1)},
            {"uF", 1e-6, Dimension::Of(-2, -1, 4, 2)},
            {"kOhm", 1e3, Dimension::Of(2, 1, -3, -2)},
            {"deg", std::numbers::pi / 180.0, {}},
            {"rev", 2.0 * std::numbers::pi, {}},
            {"mrad", 1e-3, {}},
            {"%", 0.01, {}},
        };
        ExpectUnits(rows);
    }

    TEST(UnitTest, AWholeSymbolWinsOverAPrefixAndASymbol) {
        const UnitRow rows[] = {
            {"min", 60.0, Dimension::Of(0, 0, 1)},           {"mol", 1.0, Dimension::Of(0, 0, 0, 0, 0, 1)}, {"T", 1.0, Dimension::Of(0, 1, -2, -1)},   {"h", 3600.0, Dimension::Of(0, 0, 1)},
            {"cd", 1.0, Dimension::Of(0, 0, 0, 0, 0, 0, 1)}, {"Pa", 1.0, Dimension::Of(-1, 1, -2)},         {"mT", 1e-3, Dimension::Of(0, 1, -2, -1)},
        };
        ExpectUnits(rows);
    }

    TEST(UnitTest, ProductsQuotientsAndPowersReadLeftToRight) {
        Dimension toughness = Dimension::Of(0, 1, -2);
        toughness.halves[0] = -1;
        const UnitRow rows[] = {
            {"N*m", 1.0, Dimension::Of(2, 1, -2)},
            {"N/mm^2", 1e6, Dimension::Of(-1, 1, -2)},
            {"mm^2", 1e-6, Dimension::Of(2)},
            {"m/s/s", 1.0, Dimension::Of(1, 0, -2)},
            {"m/s*s", 1.0, Dimension::Of(1)},
            {"s^-1", 1.0, Dimension::Of(0, 0, -1)},
            {"rev/min", 2.0 * std::numbers::pi / 60.0, Dimension::Of(0, 0, -1)},
            {"MPa*m^0.5", 1e6, toughness},
            {"mm^-1.0", 1e3, Dimension::Of(-1)},
        };
        ExpectUnits(rows);
    }

    TEST(UnitTest, ABadTextIsRefusedAtItsByte) {
        const RefusalRow rows[] = {
            {"furlong", 1, "unknown unit 'furlong'"},
            {"N*xm", 3, "unknown unit 'xm'"},
            {"ktm", 1, "unknown unit"},
            {"kmin", 1, "unknown unit"},
            {"degC", 1, "use K"},
            {"W/degF", 3, "use K"},
            {"N*", 3, "expected a unit symbol"},
            {"*N", 1, "expected a unit symbol"},
            {"1/s", 1, "expected a unit symbol"},
            {"N m", 2, "expected '*' or '/'"},
            {"(N)", 1, "expected a unit symbol"},
            {"m2", 2, "expected '*' or '/'"},
            {"m^", 3, "whole or half"},
            {"m^x", 3, "whole or half"},
            {"m^0.25", 3, "whole or half"},
            {"m^33", 3, "whole or half"},
            {"m^--1", 3, "whole or half"},
            {"m^32*m", 6, "out of range"},
            {"Tm^32", 1, "out of range"},
        };
        for (const RefusalRow& row : rows) {
            SCOPED_TRACE(String{row.text}.c_str());
            const std::expected<Unit, ProgramError> unit = ParseUnit(row.text);
            ASSERT_FALSE(unit.has_value());
            EXPECT_EQ(unit.error().column, row.column) << unit.error().message.c_str();
            EXPECT_NE(StringView{unit.error().message}.find(row.says), StringView::npos) << unit.error().message.c_str();
        }
    }

    TEST(UnitTest, AnOverlongTextIsRefused) {
        String text = "m";
        while (text.size() <= UnitLimits::kMaxTextBytes) {
            text += "*m";
        }
        const std::expected<Unit, ProgramError> unit = ParseUnit(text);
        ASSERT_FALSE(unit.has_value());
        EXPECT_EQ(unit.error().column, UnitLimits::kMaxTextBytes + 1);
    }

    TEST(UnitTest, TheTextOfADimensionReadsBackAsItWithTheFactorOne) {
        const StringView units[] = {"", "N", "kN*m", "MPa", "W", "mV", "kOhm", "kg", "m/s^2", "s^-1", "A^-2*s^-1", "MPa*m^0.5", "J/kg/K", "mol/L", "mm^4", "uF", "m^32/s^32"};
        for (const StringView source : units) {
            SCOPED_TRACE(String{source}.c_str());
            const Unit unit = Require(ParseUnit(source));
            const String text = DimensionText(unit.dimension);
            const Unit back = Require(ParseUnit(text));
            EXPECT_EQ(back.dimension, unit.dimension) << text.c_str();
            EXPECT_DOUBLE_EQ(back.factor, 1.0) << text.c_str();
        }
    }

    TEST(UnitTest, MessagesNameTheCommonDerivedUnits) {
        EXPECT_EQ(DimensionText(Require(ParseUnit("kN")).dimension), "N");
        EXPECT_EQ(DimensionText(Require(ParseUnit("J")).dimension), "N*m");
        EXPECT_EQ(DimensionText(Require(ParseUnit("N/mm^2")).dimension), "Pa");
        EXPECT_EQ(DimensionText(Require(ParseUnit("m/s")).dimension), "m/s");
        EXPECT_EQ(DimensionText(Dimension{}), "");
    }

}  // namespace BECore::Tests
