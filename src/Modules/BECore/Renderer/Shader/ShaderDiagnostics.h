#pragma once

#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// One error of a shader that did not build, with the place a person opens
    struct ShaderDiagnostic {
        /// The file as the compiler names it (a real path), or the virtual path of the descriptor
        String file;
        /// From 1; 0 when the finding names none, and so is `column`
        uint32_t line = 0;
        uint32_t column = 0;
        String message;

        [[nodiscard]] bool operator==(const ShaderDiagnostic&) const = default;
    };

    /// A finding is a tool's output: what is read of it is bounded, and the rest is dropped
    inline constexpr size_t kMaxShaderDiagnostics = 32;
    inline constexpr size_t kMaxShaderDiagnosticChars = 500;

    /**
     * @brief The errors in one finding of a shader that did not build (`ShaderProblem`), never empty
     *
     * @p descriptorFile is the virtual path of the shader's descriptor: it starts the finding and is the file of an error that names no place.
     * Each error of `slangc` is an entry with the place of its `-->` line; its warnings and notes are left out. A finding with no such error
     * (a descriptor, a missing file, another tool) is one entry of its whole text, with the line of a descriptor finding when it names one.
     */
    [[nodiscard]] Vector<ShaderDiagnostic> ParseShaderDiagnostics(StringView finding, StringView descriptorFile);

}  // namespace BECore
