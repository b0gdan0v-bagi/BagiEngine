#include "SdlGpuUpload.h"

#include <SDL3/SDL_gpu.h>

namespace BECore {

    namespace {

        bool SubmitCopies(SDL_GPUDevice& device, SDL_GPUTransferBuffer& source, FunctionRef<void(SDL_GPUCopyPass&, SDL_GPUTransferBuffer&)> record) {
            SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(&device);
            if (!commands) {
                return false;
            }
            SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(commands);
            if (!pass) {
                SDL_CancelGPUCommandBuffer(commands);
                return false;
            }
            record(*pass, source);
            SDL_EndGPUCopyPass(pass);
            return SDL_SubmitGPUCommandBuffer(commands);
        }

    }  // namespace

    bool UploadToSdlGpu(SDL_GPUDevice& device, uint32_t size, FunctionRef<void(Span<std::byte>)> fill, FunctionRef<void(SDL_GPUCopyPass&, SDL_GPUTransferBuffer&)> record) {
        SDL_GPUTransferBufferCreateInfo info{};
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        info.size = size;
        SDL_GPUTransferBuffer* source = SDL_CreateGPUTransferBuffer(&device, &info);
        if (!source) {
            return false;
        }
        bool submitted = false;
        if (void* mapped = SDL_MapGPUTransferBuffer(&device, source, false)) {
            fill(Span<std::byte>{static_cast<std::byte*>(mapped), size});
            SDL_UnmapGPUTransferBuffer(&device, source);
            submitted = SubmitCopies(device, *source, record);
        }
        SDL_ReleaseGPUTransferBuffer(&device, source);
        return submitted;
    }

}  // namespace BECore
