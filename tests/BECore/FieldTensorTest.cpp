#include <BECore/Memory/ScratchArena.h>
#include <BECore/Values/Programs/Blocks/FieldCompiler.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr FieldVariable kVariables[] = {{"m", FieldShape::Vector},      {"u", FieldShape::Vector},  {"B1", FieldShape::Scalar},   {"B2", FieldShape::Scalar},
                                                {"lambda", FieldShape::Scalar}, {"mu", FieldShape::Scalar}, {"e", FieldShape::SymTensor}, {"T", FieldShape::Matrix}};
        constexpr FieldOperator kOperators[] = {{"strain", "", FieldShape::SymTensor}, {"grad", "m", FieldShape::Matrix}, {"grad", "u", FieldShape::Matrix}};
        constexpr FieldLanguage kLanguage{.variables = kVariables, .operators = kOperators};

        constexpr FieldSource kM{FieldSourceKind::Variable, 0};
        constexpr FieldSource kSym{FieldSourceKind::Variable, 6};
        constexpr FieldSource kMatrix{FieldSourceKind::Variable, 7};
        constexpr FieldSource kStrain{FieldSourceKind::Operator, 0};
        constexpr FieldSource kGradM{FieldSourceKind::Operator, 1};
        constexpr FieldSource kGradU{FieldSourceKind::Operator, 2};

        constexpr double kM3[] = {0.6, -0.48, 0.64};
        constexpr double kU3[] = {1.0, 2.0, 3.0};
        constexpr double kB1 = -7.0;
        constexpr double kB2 = 11.0;
        constexpr double kLambda = 3.0;
        constexpr double kMu = 5.0;
        /// xx yy zz yz xz xy
        constexpr double kE[] = {0.5, -0.25, 0.75, 1.5, -2.0, 2.5};
        constexpr double kStrain6[] = {0.01, 0.02, -0.03, 0.04, -0.05, 0.06};
        /// Row by row
        constexpr double kT[] = {1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 10.0};
        constexpr double kGrad[] = {0.5, -1.0, 1.5, -2.0, 2.5, -3.0, 3.5, -4.0, 4.5};

        constexpr double kTolerance = 1e-12;

        /// One cell of every source: the components of the value and then of each derivative
        struct Cell {
            Vector<double> value;
            Vector<Vector<double>> derivatives;
        };

        [[nodiscard]] Cell Evaluate(StringView text, Span<const FieldSource> derivatives = {}, FieldShape shape = FieldShape::Scalar) {
            const std::expected<FieldProgram, ProgramError> program = CompileField(kLanguage, {.text = text, .result = shape, .derivatives = derivatives});
            if (!program.has_value()) {
                ADD_FAILURE() << text.data() << ": " << program.error().message.data();
                return {};
            }
            const FieldBinding variables[] = {{kM3, 0, nullptr},      {kU3, 0, nullptr},  {&kB1, 0, nullptr}, {&kB2, 0, nullptr},
                                              {&kLambda, 0, nullptr}, {&kMu, 0, nullptr}, {kE, 0, nullptr},   {kT, 0, nullptr}};
            const FieldBinding operators[] = {{kStrain6, 0, nullptr}, {kGrad, 0, nullptr}, {kT, 0, nullptr}};
            const size_t cells[] = {0};
            ScratchScope scope;
            FieldFrame frame(*program, scope, 1);
            frame.Run({.variables = variables, .operators = operators}, cells);

            Cell cell;
            for (size_t component = 0; component < ComponentCount(shape); ++component) {
                cell.value.push_back(frame.Value(component)[0]);
            }
            for (size_t request = 0; request < program->DerivativeCount(); ++request) {
                Vector<double>& derivative = cell.derivatives.emplace_back();
                for (size_t component = 0; component < ComponentCount(program->DerivativeShape(request)); ++component) {
                    derivative.push_back(frame.Derivative(request, component)[0]);
                }
            }
            return cell;
        }

        void ExpectComponents(const Vector<double>& actual, Span<const double> expected, StringView what) {
            ASSERT_EQ(actual.size(), expected.size()) << what.data();
            for (size_t component = 0; component < expected.size(); ++component) {
                EXPECT_NEAR(actual[component], expected[component], kTolerance) << what.data() << ", component " << component;
            }
        }

        void ExpectRefused(StringView text, uint32_t column, StringView said, const FieldLanguage& language = kLanguage) {
            const std::expected<FieldProgram, ProgramError> program = CompileField(language, {.text = text});
            ASSERT_FALSE(program.has_value()) << text.data();
            EXPECT_EQ(program.error().column, column) << text.data() << ": " << program.error().message.data();
            EXPECT_NE(StringView(program.error().message).find(said), StringView::npos) << program.error().message.data();
        }

    }  // namespace

    TEST(FieldTensorTest, AMagnetoelasticEnergyGivesTheStressAndTheFieldTogether) {
        const FieldSource derivatives[] = {kStrain, kM};

        const Cell cell = Evaluate("B1 * (m.x * m.x * strain().xx + m.y * m.y * strain().yy + m.z * m.z * strain().zz)"
                                   " + 2 * B2 * (m.x * m.y * strain().xy + m.y * m.z * strain().yz + m.z * m.x * strain().zx)",
                                   derivatives);
        ASSERT_EQ(cell.derivatives.size(), 2u);

        const auto [x, y, z] = kM3;
        const auto [xx, yy, zz, yz, xz, xy] = kStrain6;
        ExpectComponents(cell.value, Array<double, 1>{kB1 * (x * x * xx + y * y * yy + z * z * zz) + 2.0 * kB2 * (x * y * xy + y * z * yz + z * x * xz)}, "energy");
        ExpectComponents(cell.derivatives[0], Array<double, 6>{kB1 * x * x, kB1 * y * y, kB1 * z * z, kB2 * y * z, kB2 * x * z, kB2 * x * y}, "stress");
        ExpectComponents(cell.derivatives[1],
                         Array<double, 3>{2.0 * kB1 * x * xx + 2.0 * kB2 * (y * xy + z * xz), 2.0 * kB1 * y * yy + 2.0 * kB2 * (x * xy + z * yz), 2.0 * kB1 * z * zz + 2.0 * kB2 * (y * yz + x * xz)},
                         "dw/dm");
    }

    TEST(FieldTensorTest, IsotropicElasticityGivesHookesStress) {
        const FieldSource derivatives[] = {kStrain};

        const Cell cell = Evaluate("0.5 * lambda * pow(trace(strain()), 2) + mu * ddot(strain(), strain())", derivatives);
        ASSERT_EQ(cell.derivatives.size(), 1u);

        const auto [xx, yy, zz, yz, xz, xy] = kStrain6;
        const double trace = xx + yy + zz;
        const double squares = xx * xx + yy * yy + zz * zz + 2.0 * (yz * yz + xz * xz + xy * xy);
        ExpectComponents(cell.value, Array<double, 1>{0.5 * kLambda * trace * trace + kMu * squares}, "energy");
        const Array<double, 6> stress{kLambda * trace + 2.0 * kMu * xx, kLambda * trace + 2.0 * kMu * yy, kLambda * trace + 2.0 * kMu * zz, 2.0 * kMu * yz, 2.0 * kMu * xz, 2.0 * kMu * xy};
        ExpectComponents(cell.derivatives[0], stress, "stress");
    }

    TEST(FieldTensorTest, AnExchangeEnergyGivesTwiceTheGradient) {
        const FieldSource derivatives[] = {kGradM};

        const Cell cell = Evaluate("lambda * ddot(grad(m), grad(m))", derivatives);
        ASSERT_EQ(cell.derivatives.size(), 1u);

        Array<double, 9> twice{};
        double squares = 0.0;
        for (size_t component = 0; component < twice.size(); ++component) {
            twice[component] = 2.0 * kLambda * kGrad[component];
            squares += kGrad[component] * kGrad[component];
        }
        ExpectComponents(cell.value, Array<double, 1>{kLambda * squares}, "energy");
        ExpectComponents(cell.derivatives[0], twice, "dw/dgrad(m)");
    }

    TEST(FieldTensorTest, ComponentsNameTheStoredPlaces) {
        const auto number = [](StringView text) { return Evaluate(text).value[0]; };

        EXPECT_EQ(number("e.yz"), kE[3]);
        EXPECT_EQ(number("e.zy"), kE[3]);
        EXPECT_EQ(number("e.zx"), kE[4]);
        EXPECT_EQ(number("e.yx"), kE[5]);
        EXPECT_EQ(number("T.xy"), kT[1]);
        EXPECT_EQ(number("T.yx"), kT[3]);
        EXPECT_EQ(number("T.zz"), kT[8]);
        EXPECT_EQ(number("grad(u).zy"), kT[7]);
        EXPECT_EQ(number("trace(T)"), kT[0] + kT[4] + kT[8]);
        EXPECT_EQ(number("trace(e)"), kE[0] + kE[1] + kE[2]);
        EXPECT_EQ(number("ddot(T, grad(u))"), number("ddot(T, T)"));
        EXPECT_EQ(number("ddot(T, T)"), 304.0);
    }

    TEST(FieldTensorTest, ATensorIsAValueOfArithmeticAndOfChoices) {
        const Cell cell = Evaluate("select(B1 < 0, lerp(e, -strain(), 0.5) * 2 - e / 4, strain())", {}, FieldShape::SymTensor);

        Array<double, 6> expected{};
        for (size_t component = 0; component < expected.size(); ++component) {
            expected[component] = kE[component] - kStrain6[component] - kE[component] / 4.0;
        }
        ExpectComponents(cell.value, expected, "value");
    }

    TEST(FieldTensorTest, ADerivativeByAStoredTensorFollowsTheSameConvention) {
        const FieldSource derivatives[] = {kSym, kMatrix};

        const Cell cell = Evaluate("3 * e.xy + 5 * e.zz + 7 * T.yx", derivatives);
        ASSERT_EQ(cell.derivatives.size(), 2u);

        ExpectComponents(cell.derivatives[0], Array<double, 6>{0.0, 0.0, 5.0, 0.0, 0.0, 1.5}, "by e");
        ExpectComponents(cell.derivatives[1], Array<double, 9>{0.0, 0.0, 0.0, 7.0, 0.0, 0.0, 0.0, 0.0, 0.0}, "by T");
    }

    TEST(FieldTensorTest, AProgramReadsOnlyTheOperatorsOfItsFormula) {
        const std::expected<FieldProgram, ProgramError> program = CompileField(kLanguage, {.text = "ddot(grad(m), grad(m))"});
        ASSERT_TRUE(program.has_value()) << program.error().message.data();

        EXPECT_TRUE(program->Reads(kGradM));
        EXPECT_FALSE(program->Reads(kGradU));
        EXPECT_FALSE(program->Reads(kStrain));
        EXPECT_FALSE(program->Reads(kM));
    }

    TEST(FieldTensorTest, ARefusalNamesItsPlace) {
        ExpectRefused("curl(m)", 1, "unknown function 'curl'");
        ExpectRefused("trace(grad(B1))", 12, "expected grad(m) or grad(u)");
        ExpectRefused("trace(grad(m + u))", 14, "expected grad(m) or grad(u)");
        ExpectRefused("trace(grad())", 7, "expected grad(m) or grad(u)");
        ExpectRefused("trace(strain(m))", 14, "expected strain()");
        ExpectRefused("grad + 1", 1, "unknown name 'grad'");
        ExpectRefused("m.xy", 2, "'.xy' of a vector");
        ExpectRefused("e.x", 2, "'.x' of a symmetric tensor");
        ExpectRefused("T.xw", 2, "'.xw' of a matrix");
        ExpectRefused("trace(m)", 7, "takes a tensor, found a vector");
        ExpectRefused("ddot(m, m)", 6, "takes two tensors of one shape");
        ExpectRefused("ddot(e, T)", 9, "takes two tensors of one shape, found a matrix");
        ExpectRefused("e * T", 3, "a symmetric tensor and a matrix");
        ExpectRefused("e + T", 3, "a symmetric tensor and a matrix");

        const FieldOperator unread[] = {{"grad", "phi", FieldShape::Vector}};
        ExpectRefused("1", 0, "'phi', which is no variable", {.variables = kVariables, .operators = unread});
    }

}  // namespace BECore::Tests
