#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuPipeline.h>
#include <BECore/Types/Types.h>
#include <CoreWebGpu/WebGpuObjects.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class WebGpuBindings;

    /// A render pipeline of a WebGpuDevice, made from its description and the `Wgsl` modules of the shader library
    class WebGpuPipeline final : public IGpuPipeline {
    public:
        WebGpuPipeline(const PipelineDesc& desc, uint64_t deviceId, uint32_t textureSlots, WebGpuRenderPipelinePtr pipeline)
            : _desc(desc), _deviceId(deviceId), _textureSlots(textureSlots), _pipeline(std::move(pipeline)) {}

        /// As IGpuDevice::CreatePipeline() of the device @p deviceId, with the bind group layouts of @p bindings. A module the browser cannot
        /// compile is no refusal here: the device reports it later, as an error of the page
        [[nodiscard]] static std::expected<IntrusivePtr<WebGpuPipeline>, String> Create(WGPUDevice device, WebGpuBindings& bindings, uint64_t deviceId, const PipelineDesc& desc);

        const PipelineDesc& GetDesc() const override {
            return _desc;
        }
        [[nodiscard]] WGPURenderPipeline GetHandle() const {
            return _pipeline.get();
        }
        /// The textures the shader declares, in slots from 0
        [[nodiscard]] uint32_t GetTextureSlotCount() const {
            return _textureSlots;
        }
        [[nodiscard]] bool IsOwnedBy(uint64_t deviceId) const {
            return _deviceId == deviceId;
        }

    private:
        PipelineDesc _desc;
        uint64_t _deviceId = 0;
        uint32_t _textureSlots = 0;
        WebGpuRenderPipelinePtr _pipeline;
    };

}  // namespace BECore
