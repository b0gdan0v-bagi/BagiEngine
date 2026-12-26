#pragma once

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

    /**
     * The handles a resource owns, for as long as it lives: a member of the resource, whose destructor releases them. When the owner is
     * destroyed first, it releases them, Get() answers null handles from then on and the destructor does nothing.
     */
    class SdlGpuOwnedHandles {
    public:
        /// @p objects is initialized
        SdlGpuOwnedHandles(SdlGpuObjects& objects, const SdlGpuHandles& handles);
        ~SdlGpuOwnedHandles();

        // The owner keeps the address
        SdlGpuOwnedHandles(const SdlGpuOwnedHandles&) = delete;
        SdlGpuOwnedHandles& operator=(const SdlGpuOwnedHandles&) = delete;

        [[nodiscard]] const SdlGpuHandles& Get() const {
            return _handles;
        }
        /// False for a resource of another backend, and of an earlier start of the same one: its handles are no use to the device of @p objects
        [[nodiscard]] bool IsOwnedBy(const SdlGpuObjects& objects) const {
            return _objects == &objects;
        }
        /// The owner, null once it let go
        [[nodiscard]] SdlGpuObjects* GetOwner() const {
            return _objects;
        }
        /// Exchanges the handles with @p other of the same owner, both staying where they are. False, nothing changed, otherwise: a handle
        /// is released by the device of the owner it stays with
        [[nodiscard]] bool SwapHandles(SdlGpuOwnedHandles& other) {
            if (!_objects || _objects != other._objects) {
                return false;
            }
            std::swap(_handles, other._handles);
            return true;
        }

    private:
        friend class SdlGpuObjects;

        SdlGpuObjects* _objects = nullptr;
        SdlGpuHandles _handles;
    };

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
        friend class SdlGpuOwnedHandles;

        void Adopt(SdlGpuOwnedHandles& owner);
        void Release(SdlGpuOwnedHandles& owner);

        SDL_GPUDevice* _device = nullptr;
        Vector<SdlGpuOwnedHandles*> _owners;
    };

}  // namespace BECore
