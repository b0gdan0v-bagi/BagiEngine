#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuPipeline.h>
#include <BECore/Types/Types.h>
#include <CoreWebGpu/WebGpuObjects.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class WebGpuBindings;

    /// A render pipeline of a WebGpuDevice, made from its description and the `Wgsl` modules of the shader library. WebGPU fixes in a pipeline
    /// which texture slots hold depth textures, which the description does not say: there is one API pipeline per set of such slots that has
    /// been drawn with
    class WebGpuPipeline final : public IGpuPipeline {
    public:
        /// @p vertexLocations are the inputs the shader reads
        WebGpuPipeline(const PipelineDesc& desc, uint64_t deviceId, Span<const uint32_t> vertexLocations, uint32_t textureSlots, WebGpuShaderModulePtr vertex, WebGpuShaderModulePtr fragment);

        /// As IGpuDevice::CreatePipeline() of the device @p deviceId, with the bind group layouts of @p bindings. A module the browser cannot
        /// compile is no refusal here: the device reports it later, as an error of the page
        [[nodiscard]] static std::expected<IntrusivePtr<WebGpuPipeline>, String> Create(WGPUDevice device, WebGpuBindings& bindings, uint64_t deviceId, const PipelineDesc& desc);

        const PipelineDesc& GetDesc() const override {
            return _desc;
        }
        /// The API pipeline for draws whose slots in @p depthSlots (a bit per slot) hold depth textures, made at its first use. Null when the
        /// device makes none. @p device and @p bindings are those of Create()
        [[nodiscard]] WGPURenderPipeline GetHandle(WGPUDevice device, WebGpuBindings& bindings, uint32_t depthSlots);
        /// The textures the shader declares, in slots from 0
        [[nodiscard]] uint32_t GetTextureSlotCount() const {
            return _textureSlots;
        }
        [[nodiscard]] bool IsOwnedBy(uint64_t deviceId) const {
            return _deviceId == deviceId;
        }

    private:
        struct Variant {
            uint32_t depthSlots = 0;
            WebGpuRenderPipelinePtr pipeline;
        };

        PipelineDesc _desc;
        // The attributes of the description's layouts that the shader reads: a location it does not read may be beyond what the device has
        VertexLayout _vertexInputs;
        VertexLayout _instanceInputs;
        uint64_t _deviceId = 0;
        uint32_t _textureSlots = 0;
        WebGpuShaderModulePtr _vertex;
        WebGpuShaderModulePtr _fragment;  // null without a color attachment
        Vector<Variant> _variants;
    };

}  // namespace BECore
