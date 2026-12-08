#pragma once

#include <BECore/Types/Types.h>
#include <CoreWebGl/WebGlShaderTable.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The GL name of a program linked from @p sources in the current context, or what the compiler or the linker said. The caller deletes it
    /// (glDeleteProgram)
    [[nodiscard]] std::expected<uint32_t, String> LinkWebGlProgram(const WebGlShaderSources& sources);

}  // namespace BECore
