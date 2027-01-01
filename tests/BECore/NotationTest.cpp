// The typeset form of a formula (Values/Notation): the LaTeX of every construct, parentheses that keep the formula the one computed, symbols and units

#include <BECore/Values/Notation/Notation.h>
#include <BECore/Values/Notation/NotationLatex.h>
#include <BECore/Values/Notation/NotationSymbol.h>
#include <BECore/Values/Programs/ExprParser.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/ScratchScopeFixture.h>
#include <Common/TestText.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using NotationTest = ScratchScopeFixture;

    namespace {

        struct Set {
            StringView formula;
            StringView latex;
        };

        /// The LaTeX of @p formula with every name set as its own symbol; a text saying so when it cannot be set
        String Latex(StringView formula) {
            const ExprAst ast = Require(ParseExpression(formula));
            const Optional<NotationNode> tree = BuildNotation(ast, [](StringView name) { return NameSymbol(name); });
            return tree ? WriteLatex(*tree) : String("cannot be set");
        }

        void ExpectLatex(Span<const Set> rows) {
            for (const Set& row : rows) {
                SCOPED_TRACE(String{row.formula}.c_str());
                EXPECT_EQ(Latex(row.formula), String{row.latex});
            }
        }

        /// The tree read back as a formula, by what a reader sees: a fraction and a fence delimit, a superscript belongs to what stands right before it
        void AppendAsRead(const NotationNode& node, String& out) {
            switch (node.kind) {
                case NotationKind::Number:
                case NotationKind::Symbol:
                    out += node.text;
                    return;
                case NotationKind::Sign:
                    switch (node.sign) {
                        case NotationSign::Plus:
                            out += " + ";
                            return;
                        case NotationSign::Minus:
                            out += " - ";
                            return;
                        case NotationSign::Dot:
                            out += " * ";
                            return;
                        case NotationSign::Negate:
                            out += "-";
                            return;
                        case NotationSign::Equal:
                            out += " == ";
                            return;
                        case NotationSign::NotEqual:
                            out += " != ";
                            return;
                        case NotationSign::Less:
                            out += " < ";
                            return;
                        case NotationSign::LessEqual:
                            out += " <= ";
                            return;
                        case NotationSign::Greater:
                            out += " > ";
                            return;
                        case NotationSign::GreaterEqual:
                            out += " >= ";
                            return;
                        case NotationSign::And:
                            out += " && ";
                            return;
                        case NotationSign::Or:
                            out += " || ";
                            return;
                        default:
                            ADD_FAILURE() << "a sign no formula of the test has";
                            return;
                    }
                case NotationKind::Row:
                    for (const NotationNode& child : node.children) {
                        AppendAsRead(child, out);
                    }
                    return;
                case NotationKind::Fraction:
                    out += "((";
                    AppendAsRead(At(node.children, 0), out);
                    out += ") / (";
                    AppendAsRead(At(node.children, 1), out);
                    out += "))";
                    return;
                case NotationKind::Power: {
                    const NotationNode& base = At(node.children, 0);
                    EXPECT_TRUE(base.kind == NotationKind::Symbol || base.kind == NotationKind::Fence || (base.kind == NotationKind::Number && !StringView{base.text}.starts_with('-')))
                        << "the exponent would bind to a part of its base";
                    out += "pow(";
                    AppendAsRead(base, out);
                    out += ", ";
                    AppendAsRead(At(node.children, 1), out);
                    out += ")";
                    return;
                }
                case NotationKind::Fence:
                    out += "(";
                    AppendAsRead(At(node.children, 0), out);
                    out += ")";
                    return;
                default:
                    ADD_FAILURE() << "a node no formula of the test has";
                    return;
            }
        }

        struct Values {
            double a = 0.0;
            double b = 0.0;
            double c = 0.0;
        };

        /// What the operators of the pairs compute, a truth as 1
        double Compute(const ExprAst& ast, ExprNodeId id, const Values& values) {
            const ExprNode& node = ast[id];
            switch (node.kind) {
                case ExprNodeKind::Number:
                    return Require(StringUtils::ParseNumber<double>(node.text));
                case ExprNodeKind::Name:
                    return StringView{node.text} == "a" ? values.a : StringView{node.text} == "b" ? values.b : values.c;
                case ExprNodeKind::Call:
                    return std::pow(Compute(ast, ast.arguments[node.firstArgument], values), Compute(ast, ast.arguments[node.firstArgument + 1], values));
                case ExprNodeKind::Unary:
                    return -Compute(ast, node.first, values);
                case ExprNodeKind::Binary: {
                    const double left = Compute(ast, node.first, values);
                    const double right = Compute(ast, node.second, values);
                    switch (node.operation) {
                        case ProgramOperation::Add:
                            return left + right;
                        case ProgramOperation::Sub:
                            return left - right;
                        case ProgramOperation::Mul:
                            return left * right;
                        case ProgramOperation::Div:
                            return left / right;
                        case ProgramOperation::Eq:
                            return left == right;
                        case ProgramOperation::Ne:
                            return left != right;
                        case ProgramOperation::Lt:
                            return left < right;
                        case ProgramOperation::Le:
                            return left <= right;
                        case ProgramOperation::Gt:
                            return left > right;
                        case ProgramOperation::Ge:
                            return left >= right;
                        case ProgramOperation::And:
                            return left != 0.0 && right != 0.0;
                        case ProgramOperation::Or:
                            return left != 0.0 || right != 0.0;
                        default:
                            ADD_FAILURE() << "an operator no formula of the test has";
                            return 0.0;
                    }
                }
                default:
                    ADD_FAILURE() << "a node no formula of the test has";
                    return 0.0;
            }
        }

        /// Whether the formula a reader takes from the typeset one computes what @p formula does
        void ExpectReadsAsComputed(StringView formula) {
            SCOPED_TRACE(String{formula}.c_str());
            const ExprAst ast = Require(ParseExpression(formula));
            const Optional<NotationNode> tree = BuildNotation(ast, [](StringView name) { return NameSymbol(name); });
            ASSERT_TRUE(tree.has_value());
            String read;
            AppendAsRead(*tree, read);
            SCOPED_TRACE(read.c_str());
            const ExprAst again = Require(ParseExpression(read));
            constexpr Values kValues[] = {{7, 3, 5}, {-2, 11, 13}, {2, 2, 3}, {3, 5, 2}, {1, 0, 1}, {0, 1, -1}, {5, -5, 4}};
            for (const Values& values : kValues) {
                const double computed = Compute(ast, ast.root, values);
                const double shown = Compute(again, again.root, values);
                EXPECT_TRUE(computed == shown || (std::isnan(computed) && std::isnan(shown))) << "a=" << values.a << " b=" << values.b << " c=" << values.c << ": " << computed << " and " << shown;
            }
        }

    }  // namespace

    TEST_F(NotationTest, OperatorsHaveTheirSigns) {
        const Set rows[] = {
            {"a + b - c", "a + b - c"},
            {"a * b", "a \\cdot b"},
            {"a / b", "\\frac{a}{b}"},
            {"-a", "-a"},
            {"!(a < b)", "\\lnot \\left(a < b\\right)"},
            {"a == b", "a = b"},
            {"a != b", "a \\neq b"},
            {"a < b && a <= c", "a < b \\land a \\le c"},
            {"a > b || a >= c", "a > b \\lor a \\ge c"},
            {"true", "\\mathrm{true}"},
        };
        ExpectLatex(rows);
    }

    TEST_F(NotationTest, FunctionsAreSetAsMathematicsWritesThem) {
        const Set rows[] = {
            {"pow(a, b + 1)", "a^{b + 1}"},
            {"exp(a * b)", "e^{a \\cdot b}"},
            {"sqrt(a + b)", "\\sqrt{a + b}"},
            {"abs(a - b)", "\\left|a - b\\right|"},
            {"floor(a)", "\\left\\lfloor a\\right\\rfloor"},
            {"ceil(a / b)", "\\left\\lceil\\frac{a}{b}\\right\\rceil"},
            {"log(a)", "\\ln\\left(a\\right)"},
            {"log10(a)", "\\log_{10}\\left(a\\right)"},
            {"sin(a) + cos(a) + tan(a)", "\\sin\\left(a\\right) + \\cos\\left(a\\right) + \\tan\\left(a\\right)"},
            {"asin(a) + acos(a) + atan(a)", "\\arcsin\\left(a\\right) + \\arccos\\left(a\\right) + \\arctan\\left(a\\right)"},
            {"min(a, b) + max(a, b)", "\\min\\left(a, b\\right) + \\max\\left(a, b\\right)"},
            {"clamp(a, b, c)", "\\operatorname{clamp}\\left(a, b, c\\right)"},
            {"lerp(a, b, c)", "\\operatorname{lerp}\\left(a, b, c\\right)"},
            {"atan2(a + b, c)", "\\operatorname{atan2}\\left(a + b, c\\right)"},
            {"select(a < b, a, -b)", "\\operatorname{select}\\left(a < b, a, -b\\right)"},
            {"round(a)", "\\operatorname{round}\\left(a\\right)"},
            {"int(a) + double(b)", "\\operatorname{int}\\left(a\\right) + \\operatorname{double}\\left(b\\right)"},
        };
        ExpectLatex(rows);
    }

    TEST_F(NotationTest, ParenthesesComeFromTheTree) {
        const Set rows[] = {
            {"(a * b) + c", "a \\cdot b + c"},
            {"(a + b) * c", "\\left(a + b\\right) \\cdot c"},
            {"a + (b + c)", "a + b + c"},
            {"a * (b * c)", "a \\cdot b \\cdot c"},
            {"a - (b - c)", "a - \\left(b - c\\right)"},
            {"a - (b + c)", "a - \\left(b + c\\right)"},
            {"(a - b) - c", "a - b - c"},
            {"a - (b + c) * d", "a - \\left(b + c\\right) \\cdot d"},
            {"a - -b", "a - \\left(-b\\right)"},
            {"a * -2", "a \\cdot \\left(-2\\right)"},
            {"a + -b * c", "a + \\left(-b \\cdot c\\right)"},
            {"-(a + b)", "-\\left(a + b\\right)"},
            {"-(a * b)", "-a \\cdot b"},
            {"-(-a)", "-\\left(-a\\right)"},
            {"(a + b) / (c - d)", "\\frac{a + b}{c - d}"},
            {"(a < b) == (c < d)", "\\left(a < b\\right) = \\left(c < d\\right)"},
            {"(a == b) != c", "\\left(a = b\\right) \\neq c"},
            {"(a || b) && c", "\\left(a \\lor b\\right) \\land c"},
            {"a && b || c", "a \\land b \\lor c"},
            {"pow(a, 2)", "a^{2}"},
            {"pow(2, a)", "2^{a}"},
            {"pow(-2, a)", "\\left(-2\\right)^{a}"},
            {"pow(a / b, 2)", "\\left(\\frac{a}{b}\\right)^{2}"},
            {"pow(pow(a, b), c)", "\\left(a^{b}\\right)^{c}"},
            {"pow(a, pow(b, c))", "a^{b^{c}}"},
            {"pow(sin(a), 2)", "\\left(\\sin\\left(a\\right)\\right)^{2}"},
            {"-pow(a, 2)", "-a^{2}"},
        };
        ExpectLatex(rows);
    }

    TEST_F(NotationTest, EveryNestingOfTwoOperatorsReadsAsTheFormulaComputed) {
        constexpr StringView kOperators[] = {"+", "-", "*", "/", "==", "!=", "<", "<=", ">", ">=", "&&", "||"};
        for (const StringView inner : kOperators) {
            for (const StringView outer : kOperators) {
                ExpectReadsAsComputed("(a {} b) {} c"_format(inner, outer));
                ExpectReadsAsComputed("a {} (b {} c)"_format(outer, inner));
            }
            ExpectReadsAsComputed("-(a {} b)"_format(inner));
            ExpectReadsAsComputed("-a {} b"_format(inner));
            ExpectReadsAsComputed("a {} -b"_format(inner));
            ExpectReadsAsComputed("a {} -2"_format(inner));
            ExpectReadsAsComputed("a {} -(b {} c)"_format(inner, inner));
            ExpectReadsAsComputed("pow(a {} b, c)"_format(inner));
            ExpectReadsAsComputed("pow(c, a {} b)"_format(inner));
            ExpectReadsAsComputed("pow(a, b) {} pow(-c, 2)"_format(inner));
        }
        ExpectReadsAsComputed("-(-a)");
        ExpectReadsAsComputed("pow(-a, 2)");
        ExpectReadsAsComputed("pow(pow(a, 2), 3)");
        ExpectReadsAsComputed("-(-a * b)");
    }

    TEST_F(NotationTest, ANameIsSplitAtItsFirstUnderscoreAndPiIsItsLetter) {
        const Set rows[] = {
            {"pi * d", "\\pi \\cdot d"},
            {"mu + Delta", "\\mu + \\Delta"},
            {"halfAngle", "\\mathit{halfAngle}"},
            {"sigma_max", "\\sigma_{\\mathrm{max}}"},
            {"d_1_2", "d_{1,2}"},
            {"tau_theta_x", "\\tau_{\\theta,x}"},
            {"_", "\\_"},
        };
        ExpectLatex(rows);
    }

    TEST_F(NotationTest, ASymbolIsWrittenByItsLettersOrNames) {
        const Set rows[] = {
            {"F", "F"},           {"sigma_max", "\\sigma_{\\mathrm{max}}"}, {"σ_max", "\\sigma_{\\mathrm{max}}"},       {"Delta_T", "\\Delta_{T}"}, {"µ", "\\mu"},
            {"d_1,2", "d_{1,2}"}, {"k_t,sigma,12", "k_{t,\\sigma,12}"},     {"eff_a1", "\\mathit{eff}_{\\mathrm{a1}}"},
        };
        for (const Set& row : rows) {
            SCOPED_TRACE(String{row.formula}.c_str());
            const std::expected<NotationNode, String> symbol = ParseSymbol(row.formula);
            ASSERT_TRUE(symbol.has_value()) << symbol.error().c_str();
            EXPECT_EQ(WriteLatex(*symbol), String{row.latex});
        }
    }

    TEST_F(NotationTest, ATextThatCouldBeACommandIsNoSymbol) {
        const StringView refused[] = {"",        "_x",  "x_",    "x__y", "x_a,", "x_,a", "x_a_b", "x1", "1x",    "\\alpha", "a{b}",
                                      "F_{max}", "F^2", "F_a b", "F_$",  "$F$",  "a b",  "é",     "F%", "F_a\\", "ab_c}",   "a_1234567890123456789012345678901234567890123456789"};
        for (const StringView text : refused) {
            SCOPED_TRACE(String{text}.c_str());
            const std::expected<NotationNode, String> symbol = ParseSymbol(text);
            ASSERT_FALSE(symbol.has_value());
            EXPECT_FALSE(symbol.error().empty());
        }
    }

    TEST_F(NotationTest, AUnitIsSetUprightFromItsText) {
        const Set rows[] = {
            {"N*m", "\\mathrm{N} \\cdot \\mathrm{m}"},
            {"mm/s", "\\mathrm{mm}/\\mathrm{s}"},
            {"J/kg/K", "\\mathrm{J}/\\left(\\mathrm{kg} \\cdot \\mathrm{K}\\right)"},
            {"N*m/s*kg", "\\mathrm{N} \\cdot \\mathrm{m} \\cdot \\mathrm{kg}/\\mathrm{s}"},
            {"MPa*m^0.5", "\\mathrm{MPa} \\cdot \\mathrm{m}^{0.5}"},
            {"s^-1", "\\mathrm{s}^{-1}"},
            {"uF", "\\mathrm{\\mu F}"},
            {"um", "\\mathrm{\\mu m}"},
            {"Ohm", "\\mathrm{\\Omega}"},
            {"kOhm", "\\mathrm{k\\Omega}"},
            {"uOhm", "\\mathrm{\\mu\\Omega}"},
            {"deg", "{}^{\\circ}"},
            {"deg^2", "{{}^{\\circ}}^{2}"},
            {"%", "\\%"},
        };
        for (const Set& row : rows) {
            SCOPED_TRACE(String{row.formula}.c_str());
            EXPECT_EQ(WriteLatex(Require(MakeUnit(row.formula))), String{row.latex});
        }
        EXPECT_FALSE(MakeUnit("\\frac").has_value());
        EXPECT_FALSE(MakeQuantity("1", "N m").has_value());
    }

    TEST_F(NotationTest, AQuantityKeepsItsNumberAndUnitTogether) {
        EXPECT_EQ(WriteLatex(Require(MakeQuantity("10.5", "mm"))), "10.5\\,\\mathrm{mm}");
        EXPECT_EQ(WriteLatex(Require(MakeQuantity("30", "deg"))), "30{}^{\\circ}");
        EXPECT_FALSE(Contains(WriteLatex(Require(MakeQuantity("30", "deg/s"))), "\\,")) << "a degree stands against its number, whatever follows it";
        EXPECT_EQ(WriteLatex(Require(MakeQuantity("12", "%"))), "12\\,\\%");
        EXPECT_EQ(WriteLatex(Require(MakeQuantity("-4", ""))), "-4");

        const Set rows[] = {
            {"pow(a, 2)", "\\left(3\\,\\mathrm{mm}\\right)^{2}"},
            {"a * a + a", "3\\,\\mathrm{mm} \\cdot 3\\,\\mathrm{mm} + 3\\,\\mathrm{mm}"},
            {"a + b", "3\\,\\mathrm{mm} + \\left(-3\\,\\mathrm{mm}\\right)"},
            {"-b", "-\\left(-3\\,\\mathrm{mm}\\right)"},
            {"b * a", "-3\\,\\mathrm{mm} \\cdot 3\\,\\mathrm{mm}"},
            {"pow(c, 2)", "\\left(1.2 \\cdot 10^{-6}\\,\\mathrm{m}\\right)^{2}"},
        };
        for (const Set& row : rows) {
            SCOPED_TRACE(String{row.formula}.c_str());
            const ExprAst ast = Require(ParseExpression(row.formula));
            const Optional<NotationNode> tree = BuildNotation(ast, [](StringView name) { return Require(MakeQuantity(name == "a" ? "3" : name == "b" ? "-3" : "1.2e-06", name == "c" ? "m" : "mm")); });
            EXPECT_EQ(WriteLatex(Require(tree)), String{row.latex});
        }
    }

    TEST_F(NotationTest, ANumberWithAnExponentIsAPowerOfTen) {
        const Set rows[] = {
            {"1.2e-06", "1.2 \\cdot 10^{-6}"},
            {"1e+03", "10^{3}"},
            {"2.5E10", "2.5 \\cdot 10^{10}"},
            {"a * 1.2e-06", "a \\cdot 1.2 \\cdot 10^{-6}"},
            {"pow(1e-06, 2)", "\\left(10^{-6}\\right)^{2}"},
            {"pow(1.5e7, a)", "\\left(1.5 \\cdot 10^{7}\\right)^{a}"},
        };
        ExpectLatex(rows);
        EXPECT_EQ(WriteLatex(MakeNumber("-1.2e-06")), "-1.2 \\cdot 10^{-6}");
        EXPECT_EQ(WriteLatex(MakeNumber("-1e-06")), "-10^{-6}");
    }

    TEST_F(NotationTest, TheTorqueOfAScrew) {
        EXPECT_EQ(Latex("force * d / 2 * tan(atan(lead / (pi * d)) + atan(mu / cos(halfAngle)))"),
                  "\\frac{\\mathit{force} \\cdot d}{2} \\cdot \\tan\\left(\\arctan\\left(\\frac{\\mathit{lead}}{\\pi \\cdot d}\\right) + "
                  "\\arctan\\left(\\frac{\\mu}{\\cos\\left(\\mathit{halfAngle}\\right)}\\right)\\right)");
    }

    TEST_F(NotationTest, WhatItCannotSetIsAnswered) {
        const StringView formulas[] = {"a.b", "'x'", "unknown(a)", "sqrt(a, b)", "a % b", "a[0]", "min(a, b).x", "a + b.c", "-a.b", "sin(a.b)"};
        for (const StringView formula : formulas) {
            SCOPED_TRACE(String{formula}.c_str());
            const ExprAst ast = Require(ParseExpression(formula));
            EXPECT_FALSE(BuildNotation(ast, [](StringView name) { return NameSymbol(name); }).has_value());
        }
    }

}  // namespace BECore::Tests
