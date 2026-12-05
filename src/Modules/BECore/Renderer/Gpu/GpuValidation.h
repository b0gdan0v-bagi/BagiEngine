#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <expected>

namespace BECore {

    using GpuValidation = std::expected<void, String>;

    /// The rules every IGpuDevice applies to a description, so the backends and the test double agree: the constant sizes (each at most
    /// MaxConstantsBytes() of its slot, a multiple of kConstantsAlignment), a vertex layout that fits its stride with distinct locations, depth state only
    /// with a depth attachment, a depth attachment where there is no color one.
    [[nodiscard]] GpuValidation ValidatePipelineDesc(const PipelineDesc& desc);

    /// A block for @p slot of a pipeline described by @p desc must be exactly the size the description declares
    [[nodiscard]] GpuValidation ValidateConstants(const PipelineDesc& desc, ConstantsSlot slot, size_t byteCount);

    /// The depth clear value is 0 to 1 and a depth attachment names a texture; a pass without a color attachment has a depth one and no target
    [[nodiscard]] GpuValidation ValidatePassDesc(const PassDesc& desc);

}  // namespace BECore
