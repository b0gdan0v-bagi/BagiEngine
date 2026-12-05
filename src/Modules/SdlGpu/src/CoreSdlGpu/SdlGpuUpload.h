#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstddef>
#include <cstdint>

struct SDL_GPUCopyPass;
struct SDL_GPUDevice;
struct SDL_GPUTransferBuffer;

namespace BECore {

    /// Hands @p size bytes to the GPU: @p fill writes them into a transfer buffer, and @p record records the copies out of it into a command
    /// buffer of their own, which is submitted at once (also in the middle of a frame, whose command buffer comes later). False when SDL fails
    /// (SDL_GetError()).
    [[nodiscard]] bool UploadToSdlGpu(SDL_GPUDevice& device, uint32_t size, FunctionRef<void(Span<std::byte>)> fill, FunctionRef<void(SDL_GPUCopyPass&, SDL_GPUTransferBuffer&)> record);

}  // namespace BECore
