#include <BECore/Values/Programs/Blocks/BlockGraph.h>
#include <BECore/Values/Programs/Blocks/BlockProgram.h>
#include <Common/AllocCheck.h>
#include <Common/SeededSequence.h>
#include <bit>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
        constexpr double kInfinity = std::numeric_limits<double>::infinity();
        constexpr double kUntouched = 1234.5;

        /// Values that tell apart the rules of the operations
        constexpr double kEdges[] = {0.0, -0.0, 1.0, -1.0, 0.25, 0.5, 2.5, -2.5, 3.0, 1e300, -1e-300, kInfinity, -kInfinity, kNaN};

        /// The same bits; which NaN an operation gives is not a contract
        [[nodiscard]] bool SameValue(double left, double right) {
            return std::bit_cast<uint64_t>(left) == std::bit_cast<uint64_t>(right) || (std::isnan(left) && std::isnan(right));
        }

        [[nodiscard]] double Truth(bool value) {
            return value ? 1.0 : 0.0;
        }

        struct Reference {
            BlockOp op;
            double (*apply)(double a, double b, double c);
        };

        /// Every operation as plain C++ spells it
        const Reference kReferences[] = {
            {BlockOp::Neg, [](double a, double, double) { return -a; }},
            {BlockOp::Not, [](double a, double, double) { return Truth(a == 0.0); }},
            {BlockOp::Add, [](double a, double b, double) { return a + b; }},
            {BlockOp::Sub, [](double a, double b, double) { return a - b; }},
            {BlockOp::Mul, [](double a, double b, double) { return a * b; }},
            {BlockOp::Div, [](double a, double b, double) { return a / b; }},
            {BlockOp::Eq, [](double a, double b, double) { return Truth(a == b); }},
            {BlockOp::Ne, [](double a, double b, double) { return Truth(a != b); }},
            {BlockOp::Lt, [](double a, double b, double) { return Truth(a < b); }},
            {BlockOp::Le, [](double a, double b, double) { return Truth(a <= b); }},
            {BlockOp::Gt, [](double a, double b, double) { return Truth(a > b); }},
            {BlockOp::Ge, [](double a, double b, double) { return Truth(a >= b); }},
            {BlockOp::And, [](double a, double b, double) { return Truth(a != 0.0 && b != 0.0); }},
            {BlockOp::Or, [](double a, double b, double) { return Truth(a != 0.0 || b != 0.0); }},
            {BlockOp::Select, [](double a, double b, double c) { return a != 0.0 ? b : c; }},
            {BlockOp::Min, [](double a, double b, double) { return std::isnan(a) || b < a ? b : a; }},
            {BlockOp::Max, [](double a, double b, double) { return std::isnan(a) || a < b ? b : a; }},
            {BlockOp::Abs, [](double a, double, double) { return std::fabs(a); }},
            {BlockOp::Floor, [](double a, double, double) { return std::floor(a); }},
            {BlockOp::Ceil, [](double a, double, double) { return std::ceil(a); }},
            {BlockOp::Round, [](double a, double, double) { return std::round(a); }},
            {BlockOp::Sqrt, [](double a, double, double) { return std::sqrt(a); }},
            {BlockOp::Pow, [](double a, double b, double) { return std::pow(a, b); }},
            {BlockOp::Exp, [](double a, double, double) { return std::exp(a); }},
            {BlockOp::Log, [](double a, double, double) { return std::log(a); }},
            {BlockOp::Log10, [](double a, double, double) { return std::log10(a); }},
            {BlockOp::Sin, [](double a, double, double) { return std::sin(a); }},
            {BlockOp::Cos, [](double a, double, double) { return std::cos(a); }},
            {BlockOp::Tan, [](double a, double, double) { return std::tan(a); }},
            {BlockOp::Asin, [](double a, double, double) { return std::asin(a); }},
            {BlockOp::Acos, [](double a, double, double) { return std::acos(a); }},
            {BlockOp::Atan, [](double a, double, double) { return std::atan(a); }},
            {BlockOp::Atan2, [](double a, double b, double) { return std::atan2(a, b); }},
            {BlockOp::Lerp, [](double a, double b, double c) { return std::lerp(a, b, c); }},
        };

        [[nodiscard]] BlockNodeId Apply(BlockGraph& graph, BlockOp op, const Array<BlockNodeId, kMaxBlockOperands>& operands) {
            switch (BlockOpArity(op)) {
                case 1:
                    return graph.Apply(op, operands[0]);
                case 2:
                    return graph.Apply(op, operands[0], operands[1]);
                default:
                    return graph.Apply(op, operands[0], operands[1], operands[2]);
            }
        }

        /// The registers of a program, its constants filled and its inputs loaded from `values[input][cell]`
        [[nodiscard]] Vector<double> MakeRegisters(const BlockProgram& program, const Vector<Vector<double>>& values, size_t blockCells) {
            Vector<double> registers(program.RegisterCount() * blockCells, kUntouched);
            program.FillConstants(registers.data(), blockCells);
            for (const BlockInput& input : program.Inputs()) {
                for (size_t cell = 0; cell < values[input.input].size(); ++cell) {
                    registers[input.reg * blockCells + cell] = values[input.input][cell];
                }
            }
            return registers;
        }

    }  // namespace

    TEST(BlockProgramTest, EveryOperationGivesTheBitsOfPlainCpp) {
        // Every operation but the two leaves
        ASSERT_EQ(std::size(kReferences), EnumUtils<BlockOp>::Count() - 2);

        // Every triple of edge values, one cell each
        Vector<Vector<double>> values(kMaxBlockOperands);
        for (const double a : kEdges) {
            for (const double b : kEdges) {
                for (const double c : kEdges) {
                    values[0].push_back(a);
                    values[1].push_back(b);
                    values[2].push_back(c);
                }
            }
        }
        const size_t cells = values[0].size();

        for (const Reference& reference : kReferences) {
            SCOPED_TRACE(EnumUtils<BlockOp>::ToString(reference.op).data());
            BlockGraph graph;
            const BlockNodeId root = Apply(graph, reference.op, {graph.Input(0), graph.Input(1), graph.Input(2)});
            const Optional<BlockProgram> program = BlockProgram::Lower(graph, Span<const BlockNodeId>(&root, 1));
            ASSERT_TRUE(program.has_value());

            Vector<double> registers = MakeRegisters(*program, values, cells);
            program->Run(registers.data(), cells, cells);
            for (size_t cell = 0; cell < cells; ++cell) {
                const double expected = reference.apply(values[0][cell], values[1][cell], values[2][cell]);
                const double found = registers[program->OutputRegister(0) * cells + cell];
                ASSERT_TRUE(SameValue(found, expected)) << "of " << values[0][cell] << ", " << values[1][cell] << ", " << values[2][cell] << ": " << found << ", not " << expected;
            }
        }
    }

    TEST(BlockProgramTest, ReusedRegistersChangeNoResult) {
        constexpr size_t kCells = 8;
        constexpr size_t kInputs = 6;
        constexpr size_t kOperations = 120;
        size_t reused = 0;
        size_t lateInputs = 0;
        for (uint64_t seed = 1; seed <= 200; ++seed) {
            SCOPED_TRACE(testing::Message() << "seed " << seed);
            SeededSequence random(seed);
            Vector<Vector<double>> values(kInputs);
            for (Vector<double>& input : values) {
                for (size_t cell = 0; cell < kCells; ++cell) {
                    input.push_back(random.Pick(kEdges));
                }
            }

            BlockGraph graph;
            Vector<BlockNodeId> nodes = {graph.Input(0), graph.Const(0.5)};
            for (size_t i = 0; i < kOperations; ++i) {
                // An input first named after operations were built has a later id than theirs
                if (random.Chance(1, 10)) {
                    const size_t before = graph.Size();
                    nodes.push_back(graph.Input(static_cast<uint32_t>(random.Below(kInputs))));
                    // A new node, after the input and the constant the graph began with and some operation
                    lateInputs += graph.Size() > before && before > 2 ? 1 : 0;
                }
                // Recent operands, so that values die and their registers are free to take
                const auto operand = [&] {
                    const size_t window = std::min<size_t>(nodes.size(), 6);
                    return nodes[nodes.size() - 1 - random.Below(window)];
                };
                const BlockOp op = random.Pick(kReferences).op;
                nodes.push_back(Apply(graph, op, {operand(), operand(), operand()}));
            }
            Vector<BlockNodeId> outputs = {nodes.back(), random.Pick(nodes), random.Pick(nodes)};
            const Optional<BlockProgram> program = BlockProgram::Lower(graph, Span<const BlockNodeId>(outputs.data(), outputs.size()));
            ASSERT_TRUE(program.has_value());
            reused += program->Code().size() + program->Inputs().size() + program->Constants().size() - program->RegisterCount();

            // A target over an operand would take the vectorised loop of the operation away
            for (const BlockInstruction& instruction : program->Code()) {
                for (size_t i = 0; i < BlockOpArity(instruction.op); ++i) {
                    ASSERT_NE(instruction.target, instruction.operands[i]);
                }
            }

            // Each node computed alone, into a column of its own
            Vector<Vector<double>> alone(graph.Size(), Vector<double>(kCells, 0.0));
            for (BlockNodeId id = 0; id < graph.Size(); ++id) {
                const BlockNode& node = graph[id];
                if (node.op == BlockOp::Input) {
                    alone[id] = values[node.input];
                } else if (node.op == BlockOp::Const) {
                    alone[id] = Vector<double>(kCells, node.value);
                } else {
                    RunBlockOp(node.op, alone[id].data(), alone[node.operands[0]].data(), alone[node.operands[1]].data(), alone[node.operands[2]].data(), kCells);
                }
            }

            Vector<double> registers = MakeRegisters(*program, values, kCells);
            program->Run(registers.data(), kCells, kCells);
            for (size_t output = 0; output < outputs.size(); ++output) {
                for (size_t cell = 0; cell < kCells; ++cell) {
                    ASSERT_TRUE(SameValue(registers[program->OutputRegister(output) * kCells + cell], alone[outputs[output]][cell])) << "output " << output << ", cell " << cell;
                }
            }
        }
        EXPECT_GT(reused, 0u);
        EXPECT_GT(lateInputs, 0u);
    }

    TEST(BlockProgramTest, RunsAsManyCellsAsAsked) {
        constexpr size_t kCells = 16;
        BlockGraph graph;
        const BlockNodeId root = graph.Apply(BlockOp::Add, graph.Input(0), graph.Const(1.0));
        const Optional<BlockProgram> program = BlockProgram::Lower(graph, Span<const BlockNodeId>(&root, 1));
        ASSERT_TRUE(program.has_value());
        const Vector<Vector<double>> values = {Vector<double>(kCells, 2.0)};
        for (const size_t count : {size_t{0}, size_t{1}, kCells}) {
            SCOPED_TRACE(testing::Message() << count << " cells");
            Vector<double> registers = MakeRegisters(*program, values, kCells);
            const Vector<double> before = registers;
            program->Run(registers.data(), kCells, count);
            const size_t first = program->OutputRegister(0) * kCells;
            for (size_t cell = 0; cell < kCells; ++cell) {
                EXPECT_EQ(registers[first + cell], cell < count ? 3.0 : before[first + cell]) << cell;
            }
        }
    }

    TEST(BlockProgramTest, OutputsMayBeOneNodeAnInputOrAConstant) {
        constexpr size_t kCells = 2;
        BlockGraph graph;
        const BlockNodeId x = graph.Input(0);
        const BlockNodeId square = graph.Apply(BlockOp::Mul, x, x);
        // The sine takes a register after the last read of x and of the square, which as outputs they must keep
        const BlockNodeId sine = graph.Apply(BlockOp::Sin, square);
        const BlockNodeId outputs[] = {square, square, x, graph.Const(7.0), sine};
        const Optional<BlockProgram> program = BlockProgram::Lower(graph, Span<const BlockNodeId>(outputs, std::size(outputs)));
        ASSERT_TRUE(program.has_value());
        ASSERT_EQ(program->OutputCount(), std::size(outputs));

        Vector<double> registers = MakeRegisters(*program, {Vector<double>(kCells, 3.0)}, kCells);
        program->Run(registers.data(), kCells, kCells);
        const double expected[] = {9.0, 9.0, 3.0, 7.0, std::sin(9.0)};
        for (size_t output = 0; output < std::size(outputs); ++output) {
            EXPECT_EQ(registers[program->OutputRegister(output) * kCells + 1], expected[output]) << output;
        }
    }

    TEST(BlockProgramTest, RefusesMoreRegistersOrInstructionsThanItsLimits) {
        {
            BlockGraph graph;
            Vector<BlockNodeId> outputs;
            for (size_t i = 0; i < BlockProgram::kMaxRegisters; ++i) {
                outputs.push_back(graph.Input(static_cast<uint32_t>(i)));
            }
            EXPECT_TRUE(BlockProgram::Lower(graph, Span<const BlockNodeId>(outputs.data(), outputs.size())).has_value());
            outputs.push_back(graph.Const(1.0));
            EXPECT_FALSE(BlockProgram::Lower(graph, Span<const BlockNodeId>(outputs.data(), outputs.size())).has_value());
        }
        {
            BlockGraph graph;
            BlockNodeId root = graph.Input(0);
            for (size_t i = 0; i < BlockProgram::kMaxInstructions; ++i) {
                root = graph.Apply(BlockOp::Sin, root);
            }
            EXPECT_TRUE(BlockProgram::Lower(graph, Span<const BlockNodeId>(&root, 1)).has_value());
            root = graph.Apply(BlockOp::Sin, root);
            EXPECT_FALSE(BlockProgram::Lower(graph, Span<const BlockNodeId>(&root, 1)).has_value());
        }
    }

    TEST(BlockProgramTest, RunAllocatesNothing) {
        constexpr size_t kCells = 64;
        BlockGraph graph;
        const BlockNodeId x = graph.Input(0);
        const BlockNodeId root = graph.Apply(BlockOp::Lerp, x, graph.Apply(BlockOp::Sqrt, x), graph.Const(0.5));
        const Optional<BlockProgram> program = BlockProgram::Lower(graph, Span<const BlockNodeId>(&root, 1));
        ASSERT_TRUE(program.has_value());
        Vector<double> registers = MakeRegisters(*program, {Vector<double>(kCells, 2.0)}, kCells);
        ExpectNoAllocations([&] { program->Run(registers.data(), kCells, kCells); });
    }

}  // namespace BECore::Tests
