#include "SdlGpuBuffer.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Math/NumberUtils.h>
#include <CoreSdlGpu/SdlGpuUpload.h>
#include <SDL3/SDL_gpu.h>

namespace BECore {

    namespace {

        // Metal on macOS copies into a buffer in multiples of this, and three 16-bit indices are not one
        constexpr uint32_t kCopyAlignment = 4;

    }  // namespace

    IntrusivePtr<SdlGpuBuffer> SdlGpuBuffer::Create(SDL_GPUDevice& device, SdlGpuObjects& objects, const BufferDesc& desc, Span<const std::byte> initial) {
        BE_PROFILE_SCOPE("SdlGpuBuffer::Create");
        if (desc.size == 0 || desc.size > UINT32_MAX - kCopyAlignment || initial.size() > desc.size) {
            LOG_ERROR("SDL GPU: buffer '{}' of {} bytes cannot be made with {} bytes of initial data", desc.debugName.ToStringView(), desc.size, initial.size());
            return {};
        }
        const uint32_t allocated = AlignUp(desc.size, kCopyAlignment);

        SDL_GPUBufferCreateInfo info{};
        info.usage = desc.usage == BufferUsage::Vertex ? SDL_GPU_BUFFERUSAGE_VERTEX : SDL_GPU_BUFFERUSAGE_INDEX;
        info.size = allocated;
        SdlGpuHandles handles;
        handles.buffer = SDL_CreateGPUBuffer(&device, &info);
        const bool filled = handles.buffer && UploadToSdlGpu(
                                                  device, allocated,
                                                  [initial](Span<std::byte> bytes) {
                                                      std::memset(bytes.data(), 0, bytes.size());
                                                      if (!initial.empty()) {
                                                          std::memcpy(bytes.data(), initial.data(), initial.size());
                                                      }
                                                  },
                                                  [&handles, allocated](SDL_GPUCopyPass& pass, SDL_GPUTransferBuffer& source) {
                                                      const SDL_GPUTransferBufferLocation from{&source, 0};
                                                      const SDL_GPUBufferRegion to{handles.buffer, 0, allocated};
                                                      SDL_UploadToGPUBuffer(&pass, &from, &to, false);
                                                  });
        if (!filled) {
            LOG_ERROR("SDL GPU: buffer '{}' of {} bytes could not be made: {}", desc.debugName.ToStringView(), desc.size, SDL_GetError());
            handles.Release(device);
            return {};
        }
        return New<SdlGpuBuffer>(desc, objects, handles);
    }

}  // namespace BECore
