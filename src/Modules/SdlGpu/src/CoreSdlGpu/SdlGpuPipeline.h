#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuPipeline.h>
#include <BECore/Types/Types.h>
#include <CoreSdlGpu/SdlGpuDriver.h>
#include <CoreSdlGpu/SdlGpuObjects.h>
#include <cstdint>
#include <expected>

struct SDL_GPUDevice;
struct SDL_GPUGraphicsPipeline;

namespace BECore {

    /// The vertex buffer slots of a pipeline: the vertices, and the instances of one with an instance layout
    inline constexpr uint32_t kSdlGpuVertexSlot = 0;
    inline constexpr uint32_t kSdlGpuInstanceSlot = 1;

    /// A pipeline of a PipelineDesc and a shader of the build
    class SdlGpuPipeline final : public IGpuPipeline {
    public:
        SdlGpuPipeline(const PipelineDesc& desc, uint32_t textureSlots, SdlGpuObjects& objects, const SdlGpuHandles& handles) : _desc(desc), _textureSlots(textureSlots), _handles(objects, handles) {}

        /// A pipeline of @p desc on @p device, which runs on @p driver and whose resources @p objects owns, or why not: ValidatePipelineDesc()
        /// or ValidatePipelineShader() refuses it, the build has no such shader for the driver, a stride or an offset Metal does not take, or
        /// SDL fails
        [[nodiscard]] static std::expected<IntrusivePtr<SdlGpuPipeline>, String> Create(SDL_GPUDevice& device, SdlGpuDriver driver, SdlGpuObjects& objects, const PipelineDesc& desc);

        const PipelineDesc& GetDesc() const override {
            return _desc;
        }
        /// Null once the owner is destroyed
        [[nodiscard]] SDL_GPUGraphicsPipeline* GetSdlPipeline() const {
            return _handles.Get().pipeline;
        }
        [[nodiscard]] bool IsOwnedBy(const SdlGpuObjects& objects) const {
            return _handles.IsOwnedBy(objects);
        }
        /// The texture slots the shader reads, from 0
        [[nodiscard]] uint32_t GetTextureSlotCount() const {
            return _textureSlots;
        }

    private:
        PipelineDesc _desc;
        uint32_t _textureSlots = 0;
        SdlGpuOwnedHandles _handles;
    };

}  // namespace BECore
