#include <BECore/Math/Vec3d.h>
#include <BECore/Memory/ScratchArena.h>
#include <BECore/Values/Programs/Blocks/FieldCompiler.h>
#include <BECore/Values/Programs/ExprAst.h>
#include <cmath>
#include <gtest/gtest.h>
#include <numbers>

namespace BECore::Tests {

    namespace {

        constexpr FieldVariable kVariables[] = {{"m", FieldShape::Vector}, {"u", FieldShape::Vector}, {"K", FieldShape::Scalar}, {"cell.T", FieldShape::Scalar}};
        constexpr CompileConstant kConstants[] = {{"mu0", 4e-7}};
        constexpr FieldLanguage kLanguage{.variables = kVariables, .constants = kConstants};

        constexpr Vec3d kM{0.6, -0.8, 0.25};
        constexpr Vec3d kU{1.5, 2.0, -3.0};
        constexpr double kK = -7.0;
        constexpr double kT = 300.0;

        /// The value of a formula in one cell of the language's variables, every component
        [[nodiscard]] Vector<double> Evaluate(StringView text, FieldShape shape = FieldShape::Scalar, const Vec3d& m = kM) {
            const std::expected<FieldProgram, ProgramError> program = CompileField(kLanguage, {.text = text, .result = shape});
            if (!program.has_value()) {
                ADD_FAILURE() << text.data() << ": " << program.error().message.data();
                return Vector<double>(ComponentCount(shape), 0.0);
            }
            const FieldBinding variables[] = {{&m.x, 0, nullptr}, {&kU.x, 0, nullptr}, {&kK, 0, nullptr}, {&kT, 0, nullptr}};
            const size_t cells[] = {0};
            ScratchScope scope;
            FieldFrame frame(*program, scope, 1);
            frame.Run({.variables = variables}, cells);
            Vector<double> value;
            for (size_t component = 0; component < ComponentCount(shape); ++component) {
                value.push_back(frame.Value(component)[0]);
            }
            return value;
        }

        [[nodiscard]] double Number(StringView text) {
            return Evaluate(text)[0];
        }

        void ExpectVector(StringView text, const Vec3d& expected, const Vec3d& m = kM) {
            const Vector<double> value = Evaluate(text, FieldShape::Vector, m);
            EXPECT_DOUBLE_EQ(value[0], expected.x) << text.data();
            EXPECT_DOUBLE_EQ(value[1], expected.y) << text.data();
            EXPECT_DOUBLE_EQ(value[2], expected.z) << text.data();
        }

        void ExpectRefused(StringView text, uint32_t column, StringView said, const FieldLanguage& language = kLanguage, FieldShape shape = FieldShape::Scalar) {
            const std::expected<FieldProgram, ProgramError> program = CompileField(language, {.text = text, .result = shape});
            ASSERT_FALSE(program.has_value()) << text.data();
            EXPECT_EQ(program.error().column, column) << text.data() << ": " << program.error().message.data();
            EXPECT_NE(StringView(program.error().message).find(said), StringView::npos) << program.error().message.data();
        }

    }  // namespace

    TEST(FieldFormulaTest, NamesAndArithmeticGiveTheNumbersOfPlainCpp) {
        EXPECT_EQ(Number("K * (1 - m.x * m.x) + -cell.T / 4"), kK * (1.0 - kM.x * kM.x) + -kT / 4.0);
        EXPECT_EQ(Number("1 / 2"), 0.5);
        EXPECT_EQ(Number("mu0 * pi"), 4e-7 * std::numbers::pi);
        EXPECT_EQ(Number("(m + u).z - (u).y"), kM.z + kU.z - kU.y);

        ExpectVector("m * K - u / 2", kM * kK - kU / 2.0);
        ExpectVector("-(K * m)", kM * -kK);
    }

    TEST(FieldFormulaTest, VectorFunctions) {
        EXPECT_DOUBLE_EQ(Number("dot(m, u)"), kM.x * kU.x + kM.y * kU.y + kM.z * kU.z);
        EXPECT_DOUBLE_EQ(Number("length(u)"), kU.Length());
        ExpectVector("cross(m, u)", {kM.y * kU.z - kM.z * kU.y, kM.z * kU.x - kM.x * kU.z, kM.x * kU.y - kM.y * kU.x});
        ExpectVector("vec3(K, m.y, 2)", {kK, kM.y, 2.0});
        ExpectVector("normalize(u)", kU.Normalized());
        ExpectVector("normalize(m)", {}, Vec3d{});
    }

    TEST(FieldFormulaTest, ARefusalNamesItsPlace) {
        ExpectRefused("K + q", 5, "unknown name 'q'");
        ExpectRefused("K * m.w", 6, "'.w' of a vector");
        ExpectRefused("K.x", 2, "'.x' of a number");
        ExpectRefused("(m + u).q", 8, "'.q'");
        ExpectRefused("K * sum(m)", 5, "unknown function 'sum'");
        ExpectRefused("K + m", 3, "a number and a vector");
        ExpectRefused("dot(m * u, u)", 7, "a vector and a vector");
        ExpectRefused("K / m", 3, "divides by a number");
        ExpectRefused("K % 2", 3, "'%'");
        ExpectRefused("dot(m)", 1, "takes 2 arguments, found 1");
        ExpectRefused("dot(m, K)", 8, "takes vectors, found a number");
        ExpectRefused("vec3(1, m, 2)", 9, "takes numbers, found a vector");
        ExpectRefused("K + 'a'", 5, "string");
        ExpectRefused("m[0]", 2, "indexes");
        ExpectRefused("1e999", 1, "out of the range");
        ExpectRefused("m", 0, "expected a number as the result, found a vector");
        ExpectRefused("K", 0, "expected a vector as the result", kLanguage, FieldShape::Vector);
    }

    TEST(FieldFormulaTest, ALanguageWhoseNamesCollideIsRefused) {
        const FieldVariable twice[] = {{"a", FieldShape::Scalar}, {"a", FieldShape::Vector}};
        const FieldVariable function[] = {{"dot", FieldShape::Scalar}};
        const FieldVariable pi[] = {{"pi", FieldShape::Scalar}};
        const FieldVariable field[] = {{"strain", FieldShape::Scalar}};
        const CompileConstant constant[] = {{"strain", 1.0}};
        const FieldOperator operators[] = {{"strain", "", FieldShape::SymTensor}};
        const FieldOperator repeated[] = {{"grad", "m", FieldShape::Matrix}, {"grad", "m", FieldShape::Matrix}};

        ExpectRefused("1", 0, "'a' twice", {.variables = twice});
        ExpectRefused("1", 0, "'dot'", {.variables = function});
        ExpectRefused("1", 0, "'pi'", {.variables = pi});
        ExpectRefused("1", 0, "'strain'", {.variables = field, .constants = constant});
        ExpectRefused("1", 0, "'strain'", {.variables = field, .operators = operators});
        ExpectRefused("1", 0, "'grad'", {.operators = repeated});
    }

    TEST(FieldFormulaTest, AHostileTextIsRefusedAndDoesNotCrash) {
        String chain = "K";
        for (size_t term = 0; term < 200; ++term) {
            chain += " + K";
        }
        EXPECT_FALSE(CompileField(kLanguage, {.text = chain}).has_value());
        const String nested = String(2000, '(') + "K" + String(2000, ')');
        EXPECT_FALSE(CompileField(kLanguage, {.text = nested}).has_value());
        const String minuses = String(2000, '-') + "K";
        EXPECT_FALSE(CompileField(kLanguage, {.text = minuses}).has_value());

        // A balanced sum of as many matrices as a tree may hold: more components alive at once than a program has registers
        constexpr size_t kTerms = 256;
        Vector<String> names;
        for (size_t term = 0; term < kTerms; ++term) {
            names.push_back(Format("a{}", term));
        }
        Vector<FieldVariable> variables;
        Vector<String> terms = names;
        for (const String& name : names) {
            variables.push_back({name, FieldShape::Matrix});
        }
        while (terms.size() > 1) {
            Vector<String> pairs;
            for (size_t term = 0; term < terms.size(); term += 2) {
                pairs.push_back(Format("({}+{})", terms[term], terms[term + 1]));
            }
            terms = std::move(pairs);
        }
        const FieldLanguage matrices{.variables = {variables.data(), variables.size()}};
        ASSERT_LT(terms[0].size(), ExprLimits::kMaxTextBytes);
        ExpectRefused(terms[0], 0, "registers", matrices, FieldShape::Matrix);
    }

}  // namespace BECore::Tests
