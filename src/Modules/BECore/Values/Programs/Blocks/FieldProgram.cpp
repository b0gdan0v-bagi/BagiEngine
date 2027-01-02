#include "FieldProgram.h"

namespace BECore {

    FieldProgram::FieldProgram(BlockProgram program, Span<const FieldInput> inputs, FieldShape result, Span<const FieldShape> derivatives)
        : _program(std::move(program)), _result(result), _derivatives(derivatives.begin(), derivatives.end()) {
        size_t outputs = ComponentCount(result);
        for (const FieldShape shape : derivatives) {
            outputs += ComponentCount(shape);
        }
        ASSERT(_program.OutputCount() == outputs);

        _inputs.reserve(_program.Inputs().size());
        for (const BlockInput& input : _program.Inputs()) {
            ASSERT(input.input < inputs.size());
            _inputs.push_back(inputs[input.input]);
        }
    }

    bool FieldProgram::Reads(FieldSource source) const {
        for (const FieldInput& input : _inputs) {
            if (input.source == source) {
                return true;
            }
        }
        return false;
    }

    FieldShape FieldProgram::DerivativeShape(size_t request) const {
        ASSERT(request < _derivatives.size());
        return _derivatives[request];
    }

    size_t FieldProgram::ValueOutput(size_t component) const {
        ASSERT(component < ComponentCount(_result));
        return component;
    }

    size_t FieldProgram::DerivativeOutput(size_t request, size_t component) const {
        ASSERT(component < ComponentCount(DerivativeShape(request)));
        size_t output = ComponentCount(_result) + component;
        for (size_t before = 0; before < request; ++before) {
            output += ComponentCount(_derivatives[before]);
        }
        return output;
    }

    FieldFrame::FieldFrame(const FieldProgram& program, ScratchScope& scope, size_t blockCells) : _program(program), _blockCells(blockCells) {
        ASSERT(blockCells >= 1);
        _registers = scope.Allocate<double>(program.Program().RegisterCount() * blockCells);
        program.Program().FillConstants(_registers, blockCells);
    }

    void FieldFrame::Run(const FieldBindings& bindings, Span<const size_t> cells) {
        ASSERT(cells.size() <= _blockCells);
        _count = cells.size();

        const Span<const BlockInput> inputs = _program.Program().Inputs();
        for (size_t place = 0; place < inputs.size(); ++place) {
            const FieldInput& input = _program.Inputs()[place];
            const Span<const FieldBinding> sources = input.source.kind == FieldSourceKind::Variable ? bindings.variables : bindings.operators;
            ASSERT(input.source.index < sources.size() && sources[input.source.index].data != nullptr);
            const FieldBinding& binding = sources[input.source.index];

            double* const values = _registers + inputs[place].reg * _blockCells;
            const double* const data = binding.data + input.component;
            if (binding.index == nullptr) {
                for (size_t i = 0; i < _count; ++i) {
                    values[i] = data[cells[i] * binding.stride];
                }
            } else {
                for (size_t i = 0; i < _count; ++i) {
                    values[i] = data[binding.index[cells[i]] * binding.stride];
                }
            }
        }

        _program.Program().Run(_registers, _blockCells, _count);
    }

    Span<const double> FieldFrame::Value(size_t component) const {
        return Output(_program.ValueOutput(component));
    }

    Span<const double> FieldFrame::Derivative(size_t request, size_t component) const {
        return Output(_program.DerivativeOutput(request, component));
    }

    Span<const double> FieldFrame::Output(size_t output) const {
        return {_registers + _program.Program().OutputRegister(output) * _blockCells, _count};
    }

}  // namespace BECore
