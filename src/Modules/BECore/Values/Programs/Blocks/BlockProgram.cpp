#include "BlockProgram.h"

namespace BECore {

    namespace {

        /// In place of the last reader of a value: no instruction releases its register
        constexpr BlockNodeId kNoReader = std::numeric_limits<BlockNodeId>::max();

    }  // namespace

    Optional<BlockProgram> BlockProgram::Lower(const BlockGraph& graph, Span<const BlockNodeId> outputs) {
        const Vector<uint8_t> needed = graph.Reachable(outputs);

        // The last node that reads each, whose instruction frees its register
        Vector<BlockNodeId> lastReader(graph.Size(), kNoReader);
        for (BlockNodeId id = 0; id < graph.Size(); ++id) {
            const BlockNode& node = graph[id];
            for (size_t i = 0; needed[id] != 0 && i < BlockOpArity(node.op); ++i) {
                lastReader[node.operands[i]] = id;
            }
        }
        for (const BlockNodeId output : outputs) {
            lastReader[output] = kNoReader;
        }

        BlockProgram program;
        Vector<uint16_t> registers(graph.Size(), 0);
        Vector<uint16_t> released;
        const auto take = [&](BlockNodeId id) {
            if (!released.empty()) {
                registers[id] = released.back();
                released.pop_back();
                return true;
            }
            if (program._registerCount == kMaxRegisters) {
                return false;
            }
            registers[id] = static_cast<uint16_t>(program._registerCount++);
            return true;
        };

        // Inputs and constants hold their values before the first instruction runs, so each has a register no instruction writes until then
        for (BlockNodeId id = 0; id < graph.Size(); ++id) {
            const BlockNode& node = graph[id];
            if (needed[id] == 0 || BlockOpArity(node.op) != 0) {
                continue;
            }
            if (!take(id)) {
                return std::nullopt;
            }
            if (node.op == BlockOp::Input) {
                program._inputs.push_back({.input = node.input, .reg = registers[id]});
            } else {
                program._constants.push_back({.reg = registers[id], .value = node.value});
                // Filled once for many blocks, so nothing may write over it
                lastReader[id] = kNoReader;
            }
        }

        for (BlockNodeId id = 0; id < graph.Size(); ++id) {
            const BlockNode& node = graph[id];
            const size_t arity = BlockOpArity(node.op);
            if (needed[id] == 0 || arity == 0) {
                continue;
            }
            if (program._code.size() == kMaxInstructions) {
                return std::nullopt;
            }
            BlockInstruction instruction{.op = node.op};
            // The target is taken before the operands are released, so it is none of them and RunBlockOp runs vectorised
            if (!take(id)) {
                return std::nullopt;
            }
            for (size_t i = 0; i < arity; ++i) {
                const BlockNodeId operand = node.operands[i];
                instruction.operands[i] = registers[operand];
                if (lastReader[operand] == id) {
                    released.push_back(registers[operand]);
                    // An operand read twice is released once
                    lastReader[operand] = kNoReader;
                }
            }
            instruction.target = registers[id];
            program._code.push_back(instruction);
        }

        program._outputs.reserve(outputs.size());
        for (const BlockNodeId output : outputs) {
            program._outputs.push_back(registers[output]);
        }
        return program;
    }

    size_t BlockProgram::OutputRegister(size_t output) const {
        ASSERT(output < _outputs.size());
        return _outputs[output];
    }

    void BlockProgram::FillConstants(double* registers, size_t blockCells) const {
        for (const BlockConstant& constant : _constants) {
            std::fill_n(registers + constant.reg * blockCells, blockCells, constant.value);
        }
    }

    void BlockProgram::Run(double* registers, size_t blockCells, size_t count) const {
        ASSERT(count <= blockCells);
        const auto at = [registers, blockCells](uint16_t reg) { return registers + reg * blockCells; };
        for (const BlockInstruction& instruction : _code) {
            RunBlockOp(instruction.op, at(instruction.target), at(instruction.operands[0]), at(instruction.operands[1]), at(instruction.operands[2]), count);
        }
    }

}  // namespace BECore
