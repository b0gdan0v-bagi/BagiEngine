#pragma once

#include <BECore/Types/Types.h>
#include <CoreWebGpu/WebGpuObjects.h>
#include <cstdint>

namespace BECore {

    class WebGpuResources;

    /// A texture and the view of all its levels, which it is sampled and drawn through
    struct WebGpuImage {
        WebGpuTexturePtr texture;
        WebGpuTextureViewPtr view;
        /// No other image of the process has had it, so it tells a new one from a released one at the same address
        uint64_t serial = 0;
    };

    /// A 2D texture of @p levels levels and its view. The caller has checked the sides and that the device takes @p format
    [[nodiscard]] WebGpuImage CreateWebGpuImage(WGPUDevice device, WGPUTextureFormat format, uint32_t width, uint32_t height, uint32_t levels, WGPUTextureUsage usage);

    /**
     * The image a resource owns, for as long as it lives: a member of the resource, whose destructor releases it. When the owner is destroyed
     * first, it releases it, the handles are null from then on and the destructor does nothing.
     */
    class WebGpuOwnedImage {
    public:
        WebGpuOwnedImage(WebGpuResources& resources, WebGpuImage image);
        ~WebGpuOwnedImage();

        // The owner keeps the address
        WebGpuOwnedImage(const WebGpuOwnedImage&) = delete;
        WebGpuOwnedImage& operator=(const WebGpuOwnedImage&) = delete;

        [[nodiscard]] WGPUTexture GetTexture() const {
            return _image.texture.get();
        }
        [[nodiscard]] WGPUTextureView GetView() const {
            return _image.view.get();
        }
        [[nodiscard]] uint64_t GetSerial() const {
            return _image.serial;
        }
        /// False for a resource of another backend, and of an earlier start of the same one
        [[nodiscard]] bool IsOwnedBy(const WebGpuResources& resources) const {
            return _resources == &resources;
        }
        /// The owner, null once it let go
        [[nodiscard]] WebGpuResources* GetOwner() const {
            return _resources;
        }
        /// Exchanges the images with @p other of the same owner. False, nothing changed, otherwise
        [[nodiscard]] bool SwapImages(WebGpuOwnedImage& other) {
            if (!_resources || _resources != other._resources) {
                return false;
            }
            std::swap(_image, other._image);
            return true;
        }

    private:
        friend class WebGpuResources;

        WebGpuResources* _resources = nullptr;
        WebGpuImage _image;
    };

    /**
     * The images the resources of one backend own on the page's device, which outlives the backend. It keeps no resource alive; it is there
     * so that their memory goes with the backend while resources are still held, and a later start finds nothing of the one before. Main
     * thread only.
     */
    class WebGpuResources {
    public:
        WebGpuResources() = default;
        ~WebGpuResources();

        WebGpuResources(const WebGpuResources&) = delete;
        WebGpuResources& operator=(const WebGpuResources&) = delete;

        /// Releases what the resources still alive own. Safe to repeat
        void Destroy();

        /// The serial of the live image whose view is @p view, 0 when none has it. It only compares the address, so a view of a released image
        /// is safe to ask about
        [[nodiscard]] uint64_t FindSerial(WGPUTextureView view) const;

        /// Commands are being recorded that are not submitted yet. A destroyed texture fails the whole submit that names it, so until
        /// EndRecording() the texture of a released resource is kept
        void BeginRecording() {
            _recording = true;
        }
        /// What was recorded has been submitted
        void EndRecording() {
            _recording = false;
            _retired.clear();
        }

    private:
        friend class WebGpuOwnedImage;

        void Release(WebGpuOwnedImage& owner);

        Vector<WebGpuOwnedImage*> _owners;
        Vector<WebGpuTexturePtr> _retired;
        bool _recording = false;
    };

}  // namespace BECore
