#include <BECore/Memory/ScratchArena.h>
#include <BECore/Values/Programs/Blocks/BlockGraph.h>
#include <BECore/Values/Programs/Blocks/BlockProgram.h>
#include <BECore/Values/Programs/Blocks/FieldProgram.h>
#include <Common/AllocCheck.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr size_t kCells = 12;
        constexpr size_t kRegions = 3;

        /// A cell of a host that keeps its fields as an array of structures, with members a program does not read
        struct Cell {
            double mass = 0.0;
            double velocity[3] = {};
            double other = 0.0;
        };

        constexpr FieldSource kVelocity{FieldSourceKind::Variable, 0};
        constexpr FieldSource kScale{FieldSourceKind::Variable, 1};
        constexpr FieldSource kUnread{FieldSourceKind::Variable, 2};
        constexpr FieldSource kForce{FieldSourceKind::Operator, 0};

        /// The value `velocity * scale + force`, a vector, and one derivative, a number: `velocity.x * scale`
        [[nodiscard]] FieldProgram AssembleProgram() {
            const FieldInput inputs[] = {{kVelocity, 0}, {kVelocity, 1}, {kVelocity, 2}, {kScale, 0}, {kForce, 0}, {kForce, 1}, {kForce, 2}, {kUnread, 0}};
            BlockGraph graph;
            const BlockNodeId scale = graph.Input(3);
            Vector<BlockNodeId> outputs;
            for (uint32_t axis = 0; axis < 3; ++axis) {
                outputs.push_back(graph.Apply(BlockOp::Add, graph.Apply(BlockOp::Mul, graph.Input(axis), scale), graph.Input(4 + axis)));
            }
            outputs.push_back(graph.Apply(BlockOp::Mul, graph.Input(0), scale));
            Optional<BlockProgram> program = BlockProgram::Lower(graph, Span<const BlockNodeId>(outputs.data(), outputs.size()));
            const FieldShape derivatives[] = {FieldShape::Scalar};
            return {std::move(*program), inputs, FieldShape::Vector, derivatives};
        }

        struct Host {
            Vector<Cell> cells;
            double scales[kRegions] = {2.0, -3.0, 0.5};
            Vector<uint32_t> regions;
            double force[3] = {10.0, 20.0, 30.0};
            FieldBinding variables[3];
            FieldBinding operators[1];

            Host() {
                for (size_t i = 0; i < kCells; ++i) {
                    const double value = static_cast<double>(i);
                    cells.push_back({value, {value + 1.0, value + 2.0, value + 3.0}, -value});
                    regions.push_back(static_cast<uint32_t>(i % kRegions));
                }
                variables[0] = {cells[0].velocity, sizeof(Cell) / sizeof(double), nullptr};
                variables[1] = {scales, 1, regions.data()};
                operators[0] = {force, 0, nullptr};
            }

            [[nodiscard]] FieldBindings Bindings() const {
                return {variables, operators};
            }

            [[nodiscard]] double Value(size_t cell, size_t axis) const {
                return cells[cell].velocity[axis] * scales[regions[cell]] + force[axis];
            }
        };

    }  // namespace

    TEST(FieldProgramTest, ReadsStructuresRegionsAndUniformValuesOfASparseList) {
        const FieldProgram program = AssembleProgram();
        const Host host;
        const size_t cells[] = {11, 0, 4, 5, 2};

        ScratchScope scope;
        FieldFrame frame(program, scope, 8);
        frame.Run(host.Bindings(), cells);

        for (size_t axis = 0; axis < 3; ++axis) {
            ASSERT_EQ(frame.Value(axis).size(), std::size(cells));
            for (size_t i = 0; i < std::size(cells); ++i) {
                EXPECT_EQ(frame.Value(axis)[i], host.Value(cells[i], axis)) << "cell " << cells[i] << ", axis " << axis;
            }
        }
        for (size_t i = 0; i < std::size(cells); ++i) {
            EXPECT_EQ(frame.Derivative(0, 0)[i], host.cells[cells[i]].velocity[0] * host.scales[host.regions[cells[i]]]);
        }
    }

    TEST(FieldProgramTest, ReadsOnlyTheSourcesTheOutputsDependOn) {
        const FieldProgram program = AssembleProgram();

        EXPECT_TRUE(program.Reads(kVelocity));
        EXPECT_TRUE(program.Reads(kScale));
        EXPECT_TRUE(program.Reads(kForce));
        EXPECT_FALSE(program.Reads(kUnread));
    }

    TEST(FieldProgramTest, AWarmArenaRunsWithoutAllocating) {
        const FieldProgram program = AssembleProgram();
        const Host host;
        const size_t cells[] = {0, 1, 2, 3};
        const auto run = [&] {
            ScratchScope scope;
            FieldFrame frame(program, scope);
            frame.Run(host.Bindings(), cells);
            EXPECT_EQ(frame.Value(0)[3], host.Value(3, 0));
        };
        run();

        ExpectNoAllocations(run);
    }

}  // namespace BECore::Tests
