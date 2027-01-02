#include <BECore/Values/Programs/Blocks/BlockGraph.h>
#include <bit>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
        constexpr double kInfinity = std::numeric_limits<double>::infinity();

        [[nodiscard]] uint64_t Bits(double value) {
            return std::bit_cast<uint64_t>(value);
        }

        /// Whether @p node of @p graph is the constant of exactly these bits
        [[nodiscard]] testing::AssertionResult IsConstant(const BlockGraph& graph, BlockNodeId node, double value) {
            if (graph[node].op != BlockOp::Const) {
                return testing::AssertionFailure() << "the node is no constant";
            }
            if (Bits(graph[node].value) != Bits(value)) {
                return testing::AssertionFailure() << "the constant is " << graph[node].value;
            }
            return testing::AssertionSuccess();
        }

    }  // namespace

    TEST(BlockGraphTest, EqualNodesAreOne) {
        BlockGraph graph;
        const BlockNodeId x = graph.Input(0);
        const BlockNodeId y = graph.Input(1);
        EXPECT_EQ(graph.Input(0), x);
        EXPECT_NE(x, y);
        EXPECT_EQ(graph.Const(2.5), graph.Const(2.5));

        const BlockNodeId sum = graph.Apply(BlockOp::Add, x, y);
        EXPECT_EQ(graph.Apply(BlockOp::Add, y, x), sum);
        EXPECT_EQ(graph.Apply(BlockOp::Mul, y, x), graph.Apply(BlockOp::Mul, x, y));
        // Only Add and Mul may swap their operands
        EXPECT_NE(graph.Apply(BlockOp::Sub, x, y), graph.Apply(BlockOp::Sub, y, x));
        EXPECT_NE(graph.Apply(BlockOp::Min, x, y), graph.Apply(BlockOp::Min, y, x));

        const size_t size = graph.Size();
        EXPECT_EQ(graph.Apply(BlockOp::Sin, sum), graph.Apply(BlockOp::Sin, sum));
        EXPECT_EQ(graph.Size(), size + 1);
    }

    TEST(BlockGraphTest, TheTwoZerosAreTwoConstants) {
        BlockGraph graph;
        EXPECT_NE(graph.Const(0.0), graph.Const(-0.0));
        EXPECT_EQ(graph.Const(kNaN), graph.Const(kNaN));
        EXPECT_TRUE(IsConstant(graph, graph.Apply(BlockOp::Neg, graph.Const(0.0)), -0.0));
    }

    TEST(BlockGraphTest, ANeutralOperandIsDropped) {
        BlockGraph graph;
        const BlockNodeId x = graph.Input(0);
        const BlockNodeId zero = graph.Const(0.0);
        const BlockNodeId negativeZero = graph.Const(-0.0);
        const BlockNodeId one = graph.Const(1.0);
        EXPECT_EQ(graph.Apply(BlockOp::Add, x, zero), x);
        EXPECT_EQ(graph.Apply(BlockOp::Add, zero, x), x);
        EXPECT_EQ(graph.Apply(BlockOp::Add, x, negativeZero), x);
        EXPECT_EQ(graph.Apply(BlockOp::Sub, x, zero), x);
        EXPECT_EQ(graph.Apply(BlockOp::Mul, x, one), x);
        EXPECT_EQ(graph.Apply(BlockOp::Mul, one, x), x);
        EXPECT_EQ(graph.Apply(BlockOp::Div, x, one), x);
        EXPECT_NE(graph.Apply(BlockOp::Sub, zero, x), x);
        EXPECT_NE(graph.Apply(BlockOp::Div, one, x), x);
    }

    TEST(BlockGraphTest, AZeroFactorOrDividendGivesZero) {
        BlockGraph graph;
        const BlockNodeId x = graph.Input(0);
        const BlockNodeId zero = graph.Const(0.0);
        EXPECT_TRUE(IsConstant(graph, graph.Apply(BlockOp::Mul, x, zero), 0.0));
        EXPECT_TRUE(IsConstant(graph, graph.Apply(BlockOp::Mul, graph.Const(-0.0), x), 0.0));
        EXPECT_TRUE(IsConstant(graph, graph.Apply(BlockOp::Div, zero, x), 0.0));
        EXPECT_EQ(graph[graph.Apply(BlockOp::Div, x, zero)].op, BlockOp::Div);
        // Nothing else is algebra: x - x of an infinity is NaN
        EXPECT_EQ(graph[graph.Apply(BlockOp::Sub, x, x)].op, BlockOp::Sub);
        EXPECT_EQ(graph[graph.Apply(BlockOp::Div, x, x)].op, BlockOp::Div);
    }

    TEST(BlockGraphTest, ASelectWithOneOutcomeIsThatBranch) {
        BlockGraph graph;
        const BlockNodeId condition = graph.Input(0);
        const BlockNodeId a = graph.Input(1);
        const BlockNodeId b = graph.Input(2);
        EXPECT_EQ(graph.Apply(BlockOp::Select, graph.Const(1.0), a, b), a);
        EXPECT_EQ(graph.Apply(BlockOp::Select, graph.Const(0.0), a, b), b);
        EXPECT_EQ(graph.Apply(BlockOp::Select, condition, a, a), a);
        EXPECT_EQ(graph[graph.Apply(BlockOp::Select, condition, a, b)].op, BlockOp::Select);
    }

    TEST(BlockGraphTest, FoldedConstantsHaveTheBitsOfARun) {
        struct Case {
            BlockOp op;
            double a;
            double b;
            /// Absent where the bits are the platform's: of a libm result and of the NaN an invalid operation makes
            Optional<double> expected;
        };
        // The NaN and signed zero rules of min and max, which the C functions do not promise
        const Case cases[] = {
            {BlockOp::Min, kNaN, 1.0, 1.0},
            {BlockOp::Min, 1.0, kNaN, 1.0},
            {BlockOp::Max, kNaN, -kInfinity, -kInfinity},
            {BlockOp::Max, 2.0, kNaN, 2.0},
            {BlockOp::Min, 0.0, -0.0, 0.0},
            {BlockOp::Min, -0.0, 0.0, -0.0},
            {BlockOp::Max, 0.0, -0.0, 0.0},
            {BlockOp::Max, -0.0, 0.0, -0.0},
            {BlockOp::Div, 1.0, -0.0, -kInfinity},
            // Two constants are evaluated before a zero factor is looked for
            {BlockOp::Mul, kInfinity, 0.0, std::nullopt},
            {BlockOp::Pow, 0.1, 3.0, std::nullopt},
        };
        for (const Case& test : cases) {
            SCOPED_TRACE(testing::Message() << EnumUtils<BlockOp>::ToString(test.op).data() << "(" << test.a << ", " << test.b << ")");
            BlockGraph graph;
            const BlockNodeId folded = graph.Apply(test.op, graph.Const(test.a), graph.Const(test.b));
            ASSERT_EQ(graph[folded].op, BlockOp::Const);
            double run = 0.0;
            RunBlockOp(test.op, &run, &test.a, &test.b, &test.b, 1);
            EXPECT_EQ(Bits(graph[folded].value), Bits(run));
            if (test.expected) {
                EXPECT_EQ(Bits(run), Bits(*test.expected));
            }
        }
    }

    TEST(BlockGraphTest, ReportsPassingItsLimitAndStaysUsable) {
        BlockGraph graph;
        const BlockNodeId first = graph.Input(0);
        BlockNodeId last = first;
        while (graph.Size() < BlockGraph::kMaxNodes) {
            last = graph.Apply(BlockOp::Sin, last);
        }
        EXPECT_FALSE(graph.Overflowed());
        EXPECT_EQ(graph.Input(0), first);
        EXPECT_FALSE(graph.Overflowed());

        const BlockNodeId beyond = graph.Apply(BlockOp::Cos, last);
        EXPECT_TRUE(graph.Overflowed());
        EXPECT_LT(beyond, BlockGraph::kMaxNodes);
        EXPECT_LT(graph.Derivative(last, 0), BlockGraph::kMaxNodes);
        EXPECT_EQ(graph.Size(), BlockGraph::kMaxNodes);
    }

}  // namespace BECore::Tests
