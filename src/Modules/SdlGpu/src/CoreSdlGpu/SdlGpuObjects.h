#pragma once

#include <BECore/Renderer/Gpu/GpuOwned.h>
#include <BECore/Types/Types.h>

struct SDL_GPUBuffer;
struct SDL_GPUDevice;
struct SDL_GPUGraphicsPipeline;
struct SDL_GPUTexture;

namespace BECore {

    class SdlGpuObjects;

    /// The SDL object a resource owns, in the member of its kind; the others are null
    struct SdlGpuHandles {
        SDL_GPUBuffer* buffer = nullptr;
        SDL_GPUTexture* texture = nullptr;
        SDL_GPUGraphicsPipeline* pipeline = nullptr;

        /// Releases what is there and nulls it. SDL destroys it once the GPU is done with it
        void Release(SDL_GPUDevice& device);
    };

    /// What a resource owns, in a member of it. Releasing it releases the handles by the device of the owner
    using SdlGpuOwnedHandles = GpuOwned<SdlGpuHandles, SdlGpuObjects>;

    /**
     * The SDL objects the resources of one backend own on its device. It keeps no object alive; it is there so that the device can be destroyed
     * while resources are still held. Main thread only.
     */
    class SdlGpuObjects {
    public:
        SdlGpuObjects() = default;
        ~SdlGpuObjects();

        SdlGpuObjects(const SdlGpuObjects&) = delete;
        SdlGpuObjects& operator=(const SdlGpuObjects&) = delete;

        /// @p device is alive until Destroy()
        void Initialize(SDL_GPUDevice& device);

        /// Releases what the resources still alive own. Safe to repeat
        void Destroy();

    private:
        friend SdlGpuOwnedHandles;

        void Adopt(SdlGpuOwnedHandles& owned);
        void Release(SdlGpuOwnedHandles& owned);

        SDL_GPUDevice* _device = nullptr;
        GpuOwnedList<SdlGpuOwnedHandles> _owners;
    };

}  // namespace BECore
