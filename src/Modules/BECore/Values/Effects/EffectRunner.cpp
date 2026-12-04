#include "EffectRunner.h"

namespace BECore {

    namespace {

        constexpr size_t kLargestEnumField = sizeof(uint64_t);

        /// The index in the low @p bytes of @p out, the order the field's own type has in memory
        void EncodeEnumIndex(uint32_t index, uint8_t bytes, uint8_t* out) {
            switch (bytes) {
                case sizeof(uint8_t): {
                    const auto value = static_cast<uint8_t>(index);
                    std::memcpy(out, &value, sizeof(value));
                    return;
                }
                case sizeof(uint16_t): {
                    const auto value = static_cast<uint16_t>(index);
                    std::memcpy(out, &value, sizeof(value));
                    return;
                }
                case sizeof(uint32_t): {
                    std::memcpy(out, &index, sizeof(index));
                    return;
                }
                default: {
                    const uint64_t value = index;
                    std::memcpy(out, &value, sizeof(value));
                    return;
                }
            }
        }

        /// Writes @p image into the field of @p step; true when a byte changed
        bool Store(const EffectStep& step, const RegisterImage& image, const Context& context, void* object) {
            auto* field = static_cast<uint8_t*>(object) + step.target.offset;
            Array<uint8_t, kLargestEnumField> encoded{};
            const uint8_t* source = image.bytes.data();
            if (step.type == ProgramType::Enum) {
                ProgramEnum index;
                std::memcpy(&index, image.bytes.data(), sizeof(index));
                EncodeEnumIndex(index.index, step.bytes, encoded.data());
                source = encoded.data();
            }
            if (std::memcmp(field, source, step.bytes) == 0) {
                return false;
            }
            std::memcpy(field, source, step.bytes);
            context.BumpVersion(step.target.level);
            return true;
        }

    }  // namespace

    EffectResult RunEffects(const EffectProgram& script, const Context& context, EmitBuffer& emitted) {
        EffectResult result;
        const Span<const EffectStep> steps = script.Steps();
        RegisterImage image;
        size_t pc = 0;
        while (pc < steps.size()) {
            const EffectStep& step = steps[pc];
            switch (step.op) {
                case EffectOp::Store: {
                    void* object = context.MutableObject(step.target.level);
                    ASSERT(object != nullptr, "RunEffects: the script stores to a level the host did not make writable (Context::SetMutable)");
                    if (object == nullptr) {
                        ++result.refused;
                    } else {
                        step.operands[0].Evaluate(context, image);
                        ++result.stores;
                        result.changed += Store(step, image, context, object) ? 1U : 0U;
                    }
                    ++pc;
                    break;
                }
                case EffectOp::JumpIfNot:
                    step.operands[0].Evaluate(context, image);
                    pc = image.bytes[0] != 0 ? pc + 1 : step.jump;
                    break;
                case EffectOp::Jump:
                    pc = step.jump;
                    break;
                case EffectOp::Emit: {
                    EmittedCommand command;
                    command.id = step.command;
                    command.count = step.count;
                    for (size_t i = 0; i < step.count; ++i) {
                        step.operands[i].Evaluate(context, command.arguments[i]);
                    }
                    if (emitted.Push(command)) {
                        ++result.emitted;
                    } else {
                        ++result.dropped;
                    }
                    ++pc;
                    break;
                }
            }
        }
        return result;
    }

}  // namespace BECore
