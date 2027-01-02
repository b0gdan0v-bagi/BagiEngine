// The typeset form of a field formula (Values/Programs/Blocks/FieldNotation over Values/Notation): the LaTeX of the energies and the parentheses

#include <BECore/Values/Notation/NotationLatex.h>
#include <BECore/Values/Notation/NotationSymbol.h>
#include <BECore/Values/Programs/Blocks/FieldNotation.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr FieldVariable kVariables[] = {{"m", FieldShape::Vector},  {"u", FieldShape::Vector}, {"H_ext", FieldShape::Vector}, {"K1", FieldShape::Scalar}, {"A", FieldShape::Scalar},
                                                {"mu", FieldShape::Scalar}, {"a", FieldShape::Scalar}, {"b", FieldShape::Vector},     {"c", FieldShape::Vector},  {"cell.T", FieldShape::Scalar}};
        constexpr FieldOperator kOperators[] = {{"strain", "", FieldShape::SymTensor}, {"grad", "m", FieldShape::Matrix}};
        constexpr FieldLanguage kLanguage{.variables = kVariables, .operators = kOperators};

        struct Set {
            StringView formula;
            StringView latex;
        };

        [[nodiscard]] String LatexOf(const Optional<NotationNode>& tree) {
            return tree ? WriteLatex(*tree) : String("cannot be set");
        }

        void ExpectLatex(Span<const Set> rows) {
            for (const Set& row : rows) {
                EXPECT_EQ(LatexOf(NotateFieldFormula(kLanguage, row.formula)), String{row.latex}) << row.formula.data();
            }
        }

    }  // namespace

    TEST(FieldNotationTest, TheEnergiesOfAFieldAreSetWithTheSignsOfVectorsAndTensors) {
        const Set rows[] = {
            {"-K1 * pow(dot(m, u), 2)", "-\\mathit{K1} \\cdot \\left(m \\cdot u\\right)^{2}"},
            {"A * ddot(grad(m), grad(m))", "A \\cdot \\left(\\operatorname{grad}\\left(m\\right) : \\operatorname{grad}\\left(m\\right)\\right)"},
            {"mu * ddot(strain(), strain()) + pow(trace(strain()), 2)", "\\mu \\cdot \\left(\\operatorname{strain}\\left(\\right) : \\operatorname{strain}\\left(\\right)\\right) + "
                                                                        "\\left(\\operatorname{tr}\\left(\\operatorname{strain}\\left(\\right)\\right)\\right)^{2}"},
            {"m.x * H_ext.y + cell.T", "m_{x} \\cdot H_{\\mathrm{ext},y} + \\mathit{cell.T}"},
        };
        ExpectLatex(rows);
    }

    TEST(FieldNotationTest, AProductOfVectorsKeepsItsParenthesesBesideAnotherProduct) {
        const Set rows[] = {
            {"dot(b, c)", "b \\cdot c"},
            {"dot(b, c) + a", "b \\cdot c + a"},
            {"dot(b, c) * a", "\\left(b \\cdot c\\right) \\cdot a"},
            {"-dot(b, c)", "-\\left(b \\cdot c\\right)"},
            {"cross(cross(b, c), m)", "\\left(b \\times c\\right) \\times m"},
            {"cross(b, dot(c, m) * u)", "b \\times \\left(\\left(c \\cdot m\\right) \\cdot u\\right)"},
            {"dot(a * b, -c)", "\\left(a \\cdot b\\right) \\cdot \\left(-c\\right)"},
            {"dot(b + c, m)", "\\left(b + c\\right) \\cdot m"},
        };
        ExpectLatex(rows);
    }

    TEST(FieldNotationTest, TheHostGivesTheSymbolsAndMayGiveAnOperatorItsOwn) {
        const auto symbol = [](StringView name) { return NameSymbol(name == "K1" ? StringView{"K_1"} : name); };
        const auto strain = [](StringView name, StringView) -> Optional<NotationNode> {
            if (name != "strain") {
                return std::nullopt;
            }
            return Require(ParseSymbol("epsilon"));
        };

        const Optional<NotationNode> tree = NotateFieldFormula(kLanguage, "K1 * strain().xy + strain().zz * grad(m).xx", symbol, strain);

        // A component of a call set as a function has no symbol to stand under
        EXPECT_EQ(LatexOf(tree), String("cannot be set"));
        EXPECT_EQ(LatexOf(NotateFieldFormula(kLanguage, "K1 * strain().xy", symbol, strain)), String("K_{1} \\cdot \\varepsilon_{xy}"));
    }

    TEST(FieldNotationTest, WhatHasNoNotationIsNone) {
        const Set rows[] = {
            {"vec3(a, a, a)", "cannot be set"},
            {"(b + c).x", "cannot be set"},
            {"a +", "cannot be set"},
        };
        ExpectLatex(rows);
    }

}  // namespace BECore::Tests
