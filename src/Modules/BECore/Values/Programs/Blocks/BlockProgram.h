#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Values/Programs/Blocks/BlockGraph.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    struct BlockInstruction {
        BlockOp op = BlockOp::Add;
        uint16_t target = 0;
        /// Registers; the first BlockOpArity(op) are read, the others are 0
        Array<uint16_t, kMaxBlockOperands> operands{};
    };

    struct BlockConstant {
        uint16_t reg = 0;
        double value = 0.0;
    };

    struct BlockInput {
        /// The index the graph knows the input by
        uint32_t input = 0;
        uint16_t reg = 0;
    };

    /**
     * The nodes a list of outputs needs, as one instruction per operation over a block of cells. A register holds a value for each cell of the block,
     * and the registers are one array of the caller's: `RegisterCount() * blockCells` doubles, register r from `r * blockCells`.
     *
     * The caller fills the constants once for the array (FillConstants), and for each block the registers of Inputs() and then calls Run. A register
     * is taken again once its value was read for the last time, except a constant's and an output's; so an input register holds its input only until
     * Run, and an output is read after it. Nothing here writes into the program, so threads share one, each with registers of its own.
     */
    class BlockProgram {
    public:
        static constexpr size_t kMaxRegisters = 1024;
        static constexpr size_t kMaxInstructions = 8192;

        /// nullopt when @p outputs need more than kMaxRegisters registers or kMaxInstructions instructions
        [[nodiscard]] static Optional<BlockProgram> Lower(const BlockGraph& graph, Span<const BlockNodeId> outputs);

        [[nodiscard]] size_t RegisterCount() const {
            return _registerCount;
        }

        [[nodiscard]] Span<const BlockInstruction> Code() const {
            return {_code.data(), _code.size()};
        }

        [[nodiscard]] Span<const BlockConstant> Constants() const {
            return {_constants.data(), _constants.size()};
        }

        /// The inputs the outputs depend on; another input of the graph has no register
        [[nodiscard]] Span<const BlockInput> Inputs() const {
            return {_inputs.data(), _inputs.size()};
        }

        [[nodiscard]] size_t OutputCount() const {
            return _outputs.size();
        }

        /// The register of the output at the place @p output of the list given to Lower
        [[nodiscard]] size_t OutputRegister(size_t output) const;

        void FillConstants(double* registers, size_t blockCells) const;

        /// Runs the first @p count cells of a block, @p count at most @p blockCells. Allocates nothing
        void Run(double* registers, size_t blockCells, size_t count) const;

    private:
        Vector<BlockInstruction> _code;
        Vector<BlockConstant> _constants;
        Vector<BlockInput> _inputs;
        Vector<uint16_t> _outputs;
        size_t _registerCount = 0;
    };

}  // namespace BECore
