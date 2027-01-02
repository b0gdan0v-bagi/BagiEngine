#pragma once

#include <BECore/Memory/ScratchArena.h>
#include <BECore/Types/Types.h>
#include <BECore/Values/Programs/Blocks/BlockProgram.h>
#include <BECore/Values/Programs/Blocks/FieldLanguage.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// One component of a source: what an input of the program's graph stands for
    struct FieldInput {
        FieldSource source;
        uint8_t component = 0;
    };

    /**
     * A BlockProgram that knows what its inputs and outputs are: which component of which source of the host each input is, and which outputs
     * are the components of the value and of each derivative. Immutable, so threads share one, each with a FieldFrame of its own.
     */
    class FieldProgram {
    public:
        /**
         * @p inputs says what `Input(i)` of the program's graph is, at the place i. The outputs of @p program are the components of the value of
         * shape @p result, then those of each derivative in the order of @p derivatives.
         */
        FieldProgram(BlockProgram program, Span<const FieldInput> inputs, FieldShape result, Span<const FieldShape> derivatives = {});

        /// Whether the program reads @p source: a host computes an operator only when it does
        [[nodiscard]] bool Reads(FieldSource source) const;

        [[nodiscard]] const BlockProgram& Program() const {
            return _program;
        }

        /// What each of `Program().Inputs()` is, at the same place
        [[nodiscard]] Span<const FieldInput> Inputs() const {
            return {_inputs.data(), _inputs.size()};
        }

        [[nodiscard]] FieldShape Result() const {
            return _result;
        }

        [[nodiscard]] size_t DerivativeCount() const {
            return _derivatives.size();
        }

        [[nodiscard]] FieldShape DerivativeShape(size_t request) const;

        /// The place of the output of a component of the value, for BlockProgram::OutputRegister
        [[nodiscard]] size_t ValueOutput(size_t component) const;

        /// The place of the output of a component of the derivative @p request
        [[nodiscard]] size_t DerivativeOutput(size_t request, size_t component) const;

    private:
        BlockProgram _program;
        Vector<FieldInput> _inputs;
        FieldShape _result = FieldShape::Scalar;
        Vector<FieldShape> _derivatives;
    };

    /**
     * The array of one source: component c of cell i is `data[(index ? index[i] : i) * stride + c]`. A stride of 0 is one value for every cell,
     * @p index a region per cell (a host's material map). It borrows both arrays.
     */
    struct FieldBinding {
        const double* data = nullptr;
        size_t stride = 0;
        const uint32_t* index = nullptr;
    };

    /// A binding per variable and per operator of the language, at its place there. One the program does not read may be left empty
    struct FieldBindings {
        Span<const FieldBinding> variables;
        Span<const FieldBinding> operators;
    };

    inline constexpr size_t kDefaultBlockCells = 256;

    /**
     * The registers of one thread, taken from the scratch arena through @p scope: the frame must not outlive the scope or the program, and stays on
     * its thread. Nothing is allocated from the heap once the arena is warm.
     *
     * The engine starts no thread for a field program: the host splits the cells, each thread with a frame. Every result is of one cell alone, so
     * neither the split nor the size of a block changes a bit; sums over cells are the host's.
     */
    class FieldFrame {
    public:
        FieldFrame(const FieldProgram& program, ScratchScope& scope, size_t blockCells = kDefaultBlockCells);

        /// Computes the cells of the list, at most `blockCells` of them
        void Run(const FieldBindings& bindings, Span<const size_t> cells);

        /// A component of the value after Run: at each place, of the cell at that place in the list
        [[nodiscard]] Span<const double> Value(size_t component) const;

        /// A component of a derivative after Run, as Value
        [[nodiscard]] Span<const double> Derivative(size_t request, size_t component) const;

    private:
        [[nodiscard]] Span<const double> Output(size_t output) const;

        const FieldProgram& _program;
        double* _registers = nullptr;
        size_t _blockCells = 0;
        size_t _count = 0;
    };

}  // namespace BECore
