#pragma once

#include <BECore/Renderer/Gpu/GpuOwned.h>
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

    /// The image a resource owns, in a member of it. Releasing it releases the image (WebGpuResources)
    class WebGpuOwnedImage final : public GpuOwned<WebGpuImage, WebGpuResources> {
    public:
        using GpuOwned::GpuOwned;

        [[nodiscard]] WGPUTexture GetTexture() const {
            return Get().texture.get();
        }
        [[nodiscard]] WGPUTextureView GetView() const {
            return Get().view.get();
        }
        [[nodiscard]] uint64_t GetSerial() const {
            return Get().serial;
        }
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
        using Owned = GpuOwned<WebGpuImage, WebGpuResources>;
        friend Owned;

        void Adopt(Owned& owned);
        void Release(Owned& owned);

        GpuOwnedList<Owned> _owners;
        Vector<WebGpuTexturePtr> _retired;
        bool _recording = false;
    };

}  // namespace BECore
