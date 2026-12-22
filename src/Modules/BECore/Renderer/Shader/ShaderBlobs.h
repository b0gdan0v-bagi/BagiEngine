#pragma once

#include <BECore/Renderer/Shader/ShaderForms.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief The compiled code of one shader: a blob per form and stage, any of which may be missing
     *
     * SPIR-V is its bytes; Metal and GLSL are the bytes of their text. A shader without a fragment stage has no fragment blob in any form, and a
     * cook of fewer forms leaves the others missing: `Find` says so with null, which is not an empty blob.
     */
    class ShaderBlobs {
    public:
        /// The code of @p form and @p stage, or null when there is none
        [[nodiscard]] const Vector<uint8_t>* Find(ShaderForm form, ShaderStage stage) const {
            const Optional<Vector<uint8_t>>& slot = _code[static_cast<size_t>(form)][static_cast<size_t>(stage)];
            return slot ? &*slot : nullptr;
        }

        /// Sets the code of @p form and @p stage, replacing what was there
        void Set(ShaderForm form, ShaderStage stage, Vector<uint8_t> code) {
            _code[static_cast<size_t>(form)][static_cast<size_t>(stage)] = std::move(code);
        }

        /// The blob of a form that is text, as a view without a terminator; empty when there is none
        [[nodiscard]] StringView Text(ShaderForm form, ShaderStage stage) const {
            const Vector<uint8_t>* code = Find(form, stage);
            return code != nullptr ? StringView(reinterpret_cast<const char*>(code->data()), code->size()) : StringView();
        }

        [[nodiscard]] bool Has(ShaderForm form, ShaderStage stage) const {
            return Find(form, stage) != nullptr;
        }

        [[nodiscard]] bool operator==(const ShaderBlobs&) const = default;

    private:
        Array<Array<Optional<Vector<uint8_t>>, kShaderStageCount>, kShaderFormCount> _code;
    };

}  // namespace BECore
