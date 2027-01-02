#include <BECore/Values/Programs/Blocks/BlockGraph.h>
#include <BECore/Values/Programs/Blocks/BlockProgram.h>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr size_t kInputs = 3;

        using Point = Array<double, kInputs>;

        /// The value of @p node where `Input(i)` is `point[i]`
        [[nodiscard]] double Evaluate(const BlockGraph& graph, BlockNodeId node, const Point& point) {
            const Optional<BlockProgram> program = BlockProgram::Lower(graph, Span<const BlockNodeId>(&node, 1));
            if (!program) {
                ADD_FAILURE() << "no program";
                return 0.0;
            }
            Vector<double> registers(program->RegisterCount(), 0.0);
            program->FillConstants(registers.data(), 1);
            for (const BlockInput& input : program->Inputs()) {
                registers[input.reg] = point[input.input];
            }
            program->Run(registers.data(), 1, 1);
            return registers[program->OutputRegister(0)];
        }

        /// Holds the derivative of @p node by every input to the central difference of @p node at @p point
        void ExpectSlopes(BlockGraph& graph, BlockNodeId node, const Point& point) {
            constexpr double kStep = 1e-6;
            constexpr double kTolerance = 1e-6;
            for (size_t input = 0; input < kInputs; ++input) {
                Point above = point;
                Point below = point;
                above[input] += kStep;
                below[input] -= kStep;
                const double difference = (Evaluate(graph, node, above) - Evaluate(graph, node, below)) / (above[input] - below[input]);
                const BlockNodeId derivative = graph.Derivative(node, static_cast<uint32_t>(input));
                EXPECT_NEAR(Evaluate(graph, derivative, point), difference, kTolerance * std::max(1.0, std::fabs(difference)))
                    << "by input " << input << " at " << point[0] << ", " << point[1] << ", " << point[2];
            }
        }

        [[nodiscard]] double Slope(BlockGraph& graph, BlockNodeId node, uint32_t input, const Point& point) {
            return Evaluate(graph, graph.Derivative(node, input), point);
        }

    }  // namespace

    TEST(BlockDerivativeTest, EveryOperationGivesTheSlopeOfACentralDifference) {
        // All positive and small enough for every operand below to be inside the domain of every operation
        const Point points[] = {{0.3, 0.7, 0.4}, {0.6, 0.2, 0.5}, {0.45, 0.8, 0.15}};
        size_t operations = 0;
        for (const BlockOp op : EnumUtils<BlockOp>::Values()) {
            if (BlockOpArity(op) == 0) {
                continue;
            }
            operations += 1;
            SCOPED_TRACE(EnumUtils<BlockOp>::ToString(op).data());
            BlockGraph graph;
            const BlockNodeId x = graph.Input(0);
            const BlockNodeId y = graph.Input(1);
            const BlockNodeId t = graph.Input(2);
            // Each operand depends on two or three inputs, so the chain rule is in every case
            const BlockNodeId a = graph.Apply(BlockOp::Add, graph.Apply(BlockOp::Mul, x, y), graph.Apply(BlockOp::Mul, graph.Const(0.2), t));
            const BlockNodeId b = graph.Apply(BlockOp::Add, graph.Apply(BlockOp::Mul, y, y), t);
            const BlockNodeId c = graph.Apply(BlockOp::Mul, x, t);
            BlockNodeId node = 0;
            if (op == BlockOp::Select) {
                node = graph.Apply(op, graph.Apply(BlockOp::Lt, x, y), a, b);
            } else if (BlockOpArity(op) == 1) {
                node = graph.Apply(op, a);
            } else if (BlockOpArity(op) == 2) {
                node = graph.Apply(op, a, b);
            } else {
                node = graph.Apply(op, a, b, c);
            }
            for (const Point& point : points) {
                ExpectSlopes(graph, node, point);
            }
        }
        EXPECT_GT(operations, 0u);
    }

    TEST(BlockDerivativeTest, AbsMinAndMaxFollowTheSideTheyTake) {
        BlockGraph graph;
        const BlockNodeId x = graph.Input(0);
        const BlockNodeId y = graph.Input(1);
        const BlockNodeId twice = graph.Apply(BlockOp::Mul, graph.Const(3.0), y);
        const Point points[] = {{-2.0, 0.5, 0.0}, {2.0, 0.5, 0.0}, {-0.25, -0.5, 0.0}};
        for (const Point& point : points) {
            ExpectSlopes(graph, graph.Apply(BlockOp::Abs, x), point);
            ExpectSlopes(graph, graph.Apply(BlockOp::Min, x, twice), point);
            ExpectSlopes(graph, graph.Apply(BlockOp::Max, x, twice), point);
        }

        // A NaN operand gives the other one, and its slope with it
        const BlockNodeId root = graph.Apply(BlockOp::Sqrt, x);
        const Point negative = {-1.0, 0.5, 0.0};
        for (const BlockOp op : {BlockOp::Min, BlockOp::Max}) {
            for (const BlockNodeId node : {graph.Apply(op, root, twice), graph.Apply(op, twice, root)}) {
                EXPECT_EQ(Slope(graph, node, 0, negative), 0.0);
                EXPECT_EQ(Slope(graph, node, 1, negative), 3.0);
            }
        }
    }

    TEST(BlockDerivativeTest, TheBranchNotTakenBringsNoNaNOrInfinity) {
        BlockGraph graph;
        const BlockNodeId x = graph.Input(0);
        const BlockNodeId y = graph.Input(1);
        const BlockNodeId zero = graph.Const(0.0);
        const BlockNodeId twice = graph.Apply(BlockOp::Mul, graph.Const(2.0), x);

        // The slope of sqrt at 0 is infinite
        const BlockNodeId rooted = graph.Apply(BlockOp::Select, graph.Apply(BlockOp::Gt, x, zero), graph.Apply(BlockOp::Sqrt, x), twice);
        EXPECT_EQ(Slope(graph, rooted, 0, {0.0, 0.0, 0.0}), 2.0);

        // x / y at y = 0, not taken, under a product, whose rule multiplies it
        const BlockNodeId divided = graph.Apply(BlockOp::Select, graph.Apply(BlockOp::Ne, y, zero), graph.Apply(BlockOp::Div, x, y), twice);
        const BlockNodeId scaled = graph.Apply(BlockOp::Mul, divided, x);
        const Point point = {3.0, 0.0, 0.0};
        EXPECT_EQ(Slope(graph, divided, 0, point), 2.0);
        EXPECT_EQ(Slope(graph, divided, 1, point), 0.0);
        EXPECT_EQ(Slope(graph, scaled, 0, point), 12.0);
        EXPECT_EQ(Slope(graph, scaled, 1, point), 0.0);
    }

    TEST(BlockDerivativeTest, AConstantExponentAsksForNoLogarithm) {
        BlockGraph graph;
        const BlockNodeId x = graph.Input(0);
        // log(-3) is NaN
        const BlockNodeId square = graph.Apply(BlockOp::Pow, x, graph.Const(2.0));
        EXPECT_EQ(Slope(graph, square, 0, {-3.0, 0.0, 0.0}), -6.0);
        // At a constant base only the exponent's part is there: pow(0, -1) of the base's would be infinite
        const BlockNodeId power = graph.Apply(BlockOp::Pow, graph.Const(2.0), x);
        EXPECT_DOUBLE_EQ(Slope(graph, power, 0, {3.0, 0.0, 0.0}), 8.0 * std::log(2.0));
    }

    TEST(BlockDerivativeTest, ASharedNodeCountsForEveryReader) {
        BlockGraph graph;
        const BlockNodeId x = graph.Input(0);
        const BlockNodeId square = graph.Apply(BlockOp::Mul, x, x);
        const BlockNodeId fourth = graph.Apply(BlockOp::Mul, square, square);
        const BlockNodeId node = graph.Apply(BlockOp::Add, fourth, graph.Apply(BlockOp::Sin, square));
        ExpectSlopes(graph, node, {0.8, 0.0, 0.0});
        // The second derivative, through the nodes of the first
        ExpectSlopes(graph, graph.Derivative(node, 0), {0.8, 0.0, 0.0});
    }

    TEST(BlockDerivativeTest, AnInputThePartDoesNotDependOnGivesZero) {
        BlockGraph graph;
        const BlockNodeId x = graph.Input(0);
        const BlockNodeId infinite = graph.Const(std::numeric_limits<double>::infinity());
        const BlockNodeId node = graph.Apply(BlockOp::Mul, infinite, graph.Apply(BlockOp::Log, x));
        const BlockNodeId derivative = graph.Derivative(node, 1);
        ASSERT_EQ(graph[derivative].op, BlockOp::Const);
        EXPECT_EQ(graph[derivative].value, 0.0);
    }

}  // namespace BECore::Tests
