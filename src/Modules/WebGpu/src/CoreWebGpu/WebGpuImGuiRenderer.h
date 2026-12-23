#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <CoreWebGpu/WebGpuBindings.h>
#include <CoreWebGpu/WebGpuPipeline.h>
#include <CoreWebGpu/WebGpuResources.h>
#include <CoreWebGpu/WebGpuRing.h>
#include <cstdint>

struct ImDrawData;
struct ImTextureData;

namespace BECore {

    /**
     * ImGui's renderer on WebGPU, with the pipeline of ImGui.slang: ImGui's vertex colours are sRGB values and the target is sRGB, so the
     * shader makes them linear. It carries out ImGui's texture requests (ImGuiBackendFlags_RendererHasTextures) and no platform windows,
     * which a page has none of. An ImTextureID is a WGPUTextureView: of a texture ImGui asked for, of a texture of the backend or of a render
     * target of it. Every call needs the current ImGui context. Main thread only.
     */
    class WebGpuImGuiRenderer {
    public:
        WebGpuImGuiRenderer() = default;
        ~WebGpuImGuiRenderer() = default;

        WebGpuImGuiRenderer(const WebGpuImGuiRenderer&) = delete;
        WebGpuImGuiRenderer& operator=(const WebGpuImGuiRenderer&) = delete;

        /// Makes the pipeline and tells ImGui what the renderer does. @p resources owns the textures ImGui asks for and is alive, with
        /// @p device, until Stop(). False (logged) leaves nothing behind
        [[nodiscard]] bool Start(WGPUDevice device, const WGPULimits& limits, WebGpuResources& resources);
        /// Releases every texture ImGui had made and every object. Safe to call when not started
        void Stop();

        [[nodiscard]] bool IsStarted() const {
            return static_cast<bool>(_pipeline);
        }

        /// A new frame: what Render() gathered for the one before is written over
        void BeginFrame();

        /// Records the draws of @p drawData into @p pass, whose attachment has the format of the back buffer and @p width x @p height pixels.
        /// A command whose texture is no live image of the resources draws nothing: a submit that names a released one fails whole
        void Render(ImDrawData& drawData, WGPUQueue queue, WGPURenderPassEncoder pass, uint32_t width, uint32_t height);

        /// Writes the geometry and the constants of the frame, before its commands are submitted
        void Upload(WGPUQueue queue);

    private:
        // The first page of a ring; a frame that needs more gets more pages
        static constexpr uint32_t kConstantsPageBytes = 4 * 1024;
        static constexpr uint32_t kGeometryPageBytes = 256 * 1024;

        void UpdateTexture(WGPUQueue queue, ImTextureData& texture);
        void DestroyTexture(ImTextureData& texture);

        WGPUDevice _device = nullptr;
        WebGpuResources* _resources = nullptr;
        IntrusivePtr<WebGpuPipeline> _pipeline;  // null when not started
        WebGpuBindings _bindings;
        WebGpuRing _constants{WGPUBufferUsage_Uniform, kConstantsPageBytes};
        WebGpuRing _geometry{WGPUBufferUsage_Vertex | WGPUBufferUsage_Index, kGeometryPageBytes};
        // The textures ImGui asked for
        Vector<UniquePtr<WebGpuOwnedImage>> _textures;
    };

}  // namespace BECore
