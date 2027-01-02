#include <BECore/Memory/ScratchArena.h>
#include <BECore/Values/Programs/Blocks/FieldCompiler.h>
#include <BECore/Values/Programs/Kernels.h>
#include <bit>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>
#include <numbers>

namespace BECore::Tests {

    namespace {

        constexpr FieldVariable kVariables[] = {{"x", FieldShape::Scalar}, {"y", FieldShape::Scalar}, {"t", FieldShape::Scalar}, {"v", FieldShape::Vector}};
        constexpr FieldLanguage kLanguage{.variables = kVariables};

        constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
        constexpr double kValues[] = {0.0, -0.0, 0.25, -0.5, 1.0, 2.5, -3.0, std::numeric_limits<double>::infinity(), kNaN};

        struct Point {
            double x = 0.0;
            double y = 0.0;
            double t = 0.0;
        };

        /// The value of a formula at each point, component by component
        [[nodiscard]] Vector<Vector<double>> Evaluate(StringView text, const Vector<Point>& points, FieldShape shape = FieldShape::Scalar) {
            Vector<Vector<double>> values(ComponentCount(shape), Vector<double>(points.size(), 0.0));
            const std::expected<FieldProgram, ProgramError> program = CompileField(kLanguage, {.text = text, .result = shape});
            if (!program.has_value()) {
                ADD_FAILURE() << text.data() << ": " << program.error().message.data();
                return values;
            }
            constexpr size_t kStride = sizeof(Point) / sizeof(double);
            constexpr double kVector[3] = {1.0, -2.0, 4.0};
            const FieldBinding variables[] = {{&points[0].x, kStride, nullptr}, {&points[0].y, kStride, nullptr}, {&points[0].t, kStride, nullptr}, {kVector, 0, nullptr}};
            Vector<size_t> cells;
            for (size_t cell = 0; cell < points.size(); ++cell) {
                cells.push_back(cell);
            }
            ScratchScope scope;
            FieldFrame frame(*program, scope, points.size());
            frame.Run({.variables = variables}, {cells.data(), cells.size()});
            for (size_t component = 0; component < values.size(); ++component) {
                const Span<const double> result = frame.Value(component);
                values[component].assign(result.begin(), result.end());
            }
            return values;
        }

        /// Every pair of edge values as x and y
        [[nodiscard]] Vector<Point> Pairs() {
            Vector<Point> points;
            for (const double x : kValues) {
                for (const double y : kValues) {
                    points.push_back({x, y, 0.5});
                }
            }
            return points;
        }

        struct Function {
            StringView text;
            double (*kernel)(const Point& point);
        };

        const Function kFunctions[] = {
            {"min(x, y)", [](const Point& p) { return Kernel::Min::Apply(p.x, p.y); }},
            {"max(x, y)", [](const Point& p) { return Kernel::Max::Apply(p.x, p.y); }},
            {"clamp(t, x, y)", [](const Point& p) { return Kernel::Clamp::Apply(p.t, p.x, p.y); }},
            {"clamp(x, y, t)", [](const Point& p) { return Kernel::Clamp::Apply(p.x, p.y, p.t); }},
            {"abs(x)", [](const Point& p) { return Kernel::Abs::Apply(p.x); }},
            {"floor(x)", [](const Point& p) { return Kernel::Floor::Apply(p.x); }},
            {"ceil(x)", [](const Point& p) { return Kernel::Ceil::Apply(p.x); }},
            {"round(x)", [](const Point& p) { return Kernel::Round::Apply(p.x); }},
            {"sqrt(x)", [](const Point& p) { return Kernel::Sqrt::Apply(p.x); }},
            {"pow(x, y)", [](const Point& p) { return Kernel::Pow::Apply(p.x, p.y); }},
            {"pow(x, 2.0)", [](const Point& p) { return Kernel::Pow::Apply(p.x, 2.0); }},
            {"pow(x, 3)", [](const Point& p) { return p.x * p.x * p.x; }},
            {"pow(x, 0)", [](const Point&) { return 1.0; }},
            {"pow(x, 17)", [](const Point& p) { return Kernel::Pow::Apply(p.x, 17.0); }},
            {"exp(x)", [](const Point& p) { return Kernel::Exp::Apply(p.x); }},
            {"log(x)", [](const Point& p) { return Kernel::Log::Apply(p.x); }},
            {"log10(x)", [](const Point& p) { return Kernel::Log10::Apply(p.x); }},
            {"sin(x)", [](const Point& p) { return Kernel::Sin::Apply(p.x); }},
            {"cos(x)", [](const Point& p) { return Kernel::Cos::Apply(p.x); }},
            {"tan(x)", [](const Point& p) { return Kernel::Tan::Apply(p.x); }},
            {"asin(x)", [](const Point& p) { return Kernel::Asin::Apply(p.x); }},
            {"acos(x)", [](const Point& p) { return Kernel::Acos::Apply(p.x); }},
            {"atan(x)", [](const Point& p) { return Kernel::Atan::Apply(p.x); }},
            {"atan2(y, x)", [](const Point& p) { return Kernel::Atan2::Apply(p.y, p.x); }},
            {"lerp(x, y, t)", [](const Point& p) { return Kernel::Lerp::Apply(p.x, p.y, p.t); }},
            {"select(x < y, x, y)", [](const Point& p) { return p.x < p.y ? p.x : p.y; }},
            {"select(x <= y && !(x >= y) || x == y, 1, 2)", [](const Point& p) { return (p.x <= p.y && !(p.x >= p.y)) || p.x == p.y ? 1.0 : 2.0; }},
            {"select(x > y != false, 1, 2)", [](const Point& p) { return p.x > p.y ? 1.0 : 2.0; }},
        };

        void ExpectRefused(StringView text, uint32_t column, StringView said, FieldShape shape = FieldShape::Scalar) {
            const std::expected<FieldProgram, ProgramError> program = CompileField(kLanguage, {.text = text, .result = shape});
            ASSERT_FALSE(program.has_value()) << text.data();
            EXPECT_EQ(program.error().column, column) << text.data() << ": " << program.error().message.data();
            EXPECT_NE(StringView(program.error().message).find(said), StringView::npos) << program.error().message.data();
        }

    }  // namespace

    TEST(FieldFormulaCallTest, EachFunctionGivesWhatTheScalarKernelGives) {
        const Vector<Point> points = Pairs();
        for (const Function& function : kFunctions) {
            SCOPED_TRACE(function.text.data());
            const Vector<double> values = Evaluate(function.text, points)[0];
            for (size_t cell = 0; cell < points.size(); ++cell) {
                const double expected = function.kernel(points[cell]);
                if (std::isnan(expected)) {
                    EXPECT_TRUE(std::isnan(values[cell])) << "x " << points[cell].x << ", y " << points[cell].y;
                } else {
                    EXPECT_EQ(values[cell], expected) << "x " << points[cell].x << ", y " << points[cell].y;
                }
            }
        }
    }

    TEST(FieldFormulaCallTest, ARaisedCosinePulseOverTime) {
        Vector<Point> points;
        for (size_t step = 0; step <= 8; ++step) {
            points.push_back({0.0, 0.0, static_cast<double>(step) - 2.0});
        }

        const Vector<double> values = Evaluate("select(t >= 0 && t <= 4, 0.5 * (1 - cos(2 * pi * t / 4)), 0)", points)[0];

        for (size_t cell = 0; cell < points.size(); ++cell) {
            const double t = points[cell].t;
            const double expected = t >= 0.0 && t <= 4.0 ? 0.5 * (1.0 - std::cos(2.0 * std::numbers::pi * t / 4.0)) : 0.0;
            EXPECT_DOUBLE_EQ(values[cell], expected) << "t " << t;
        }
    }

    TEST(FieldFormulaCallTest, AVortexOverCoordinatesAndShapesThroughSelectAndLerp) {
        const Vector<Point> points = {{3.0, 4.0, 0.25}, {-1.0, 0.0, 0.75}, {0.0, 0.0, 0.0}};

        const Vector<Vector<double>> vortex = Evaluate("normalize(vec3(-y, x, 0))", points, FieldShape::Vector);
        EXPECT_DOUBLE_EQ(vortex[0][0], -0.8);
        EXPECT_DOUBLE_EQ(vortex[1][0], 0.6);
        EXPECT_DOUBLE_EQ(vortex[1][1], -1.0);
        EXPECT_EQ(vortex[0][2], 0.0);
        EXPECT_EQ(vortex[1][2], 0.0);

        const Vector<Vector<double>> blend = Evaluate("select(x > 0, lerp(v, vec3(x, y, t), t), v)", points, FieldShape::Vector);
        EXPECT_EQ(blend[1][0], std::lerp(-2.0, 4.0, 0.25));
        EXPECT_EQ(blend[1][1], -2.0);
    }

    TEST(FieldFormulaCallTest, ARefusalNamesItsPlace) {
        ExpectRefused("x < y", 0, "found a bool");
        ExpectRefused("1 + (x < y)", 3, "takes no bool");
        ExpectRefused("-true", 1, "takes no bool");
        ExpectRefused("!x", 1, "takes a bool, found a number");
        ExpectRefused("select(x && y, 1, 2)", 10, "takes two bools");
        ExpectRefused("select(x == true, 1, 2)", 10, "two numbers or two bools");
        ExpectRefused("select(v < v, 1, 2)", 10, "compares two numbers");
        ExpectRefused("select(x, 1, 2)", 8, "a bool as the condition");
        ExpectRefused("select(x > 0, v, 1)", 18, "two values of one shape");
        ExpectRefused("select(x > 0, true, false)", 15, "two values of one shape");
        ExpectRefused("lerp(v, x, t)", 9, "two values of one shape");
        ExpectRefused("lerp(x, y, v)", 12, "a number as the weight");
        ExpectRefused("sin(v)", 5, "takes numbers, found a vector");
        ExpectRefused("max(x, y > 0)", 10, "takes numbers, found a bool");
        ExpectRefused("min(x, y, t)", 1, "takes 2 arguments, found 3");
    }

}  // namespace BECore::Tests
