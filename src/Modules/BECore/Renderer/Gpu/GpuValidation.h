#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    struct ShaderInterface;

    using GpuValidation = std::expected<void, String>;

    /// The rules every IGpuDevice applies to a description, so the backends and the test double agree: the constant sizes (each at most
    /// MaxConstantsBytes() of its slot, a multiple of kConstantsAlignment), vertex and instance layouts that fit their strides with locations distinct
    /// across both, depth state only with a depth attachment, a depth attachment where there is no color one, a storage stride that is a multiple
    /// of 4 and only next to a Frame block. A stride and an attribute offset of either layout are multiples of 4 and a stride is at most 255: the
    /// strictest of the APIs behind the backends (Metal and WebGPU for the multiple, WebGL for the maximum), so what one takes they all take.
    /// No backend has a layout rule of its own.
    [[nodiscard]] GpuValidation ValidatePipelineDesc(const PipelineDesc& desc);

    /// Why @p backend (its name in a log) made no pipeline of @p desc: the line CreatePipeline() of every backend answers with
    [[nodiscard]] String PipelineRefusal(StringView backend, const PipelineDesc& desc, StringView reason);

    /// What a backend that has the shader asks of a description: a fragment stage for a colour attachment (a depth-only pipeline may have one
    /// too, or none), the constant sizes and the storage stride the shader declares, and an attribute of one of the two layouts for every
    /// location it reads
    [[nodiscard]] GpuValidation ValidatePipelineShader(const PipelineDesc& desc, const ShaderInterface& declared);

    /// A pipeline is bound only in a pass that agrees with it on both attachments, and with a color one on its format: @p passFormat is
    /// IRenderTarget::GetColorFormat() of the pass target, Output for the back buffer. A pass without a color attachment has no format to compare.
    [[nodiscard]] GpuValidation ValidatePipelineInPass(const PipelineDesc& desc, bool passHasColor, bool passHasDepth, ColorFormat passFormat);

    /// IGpuDevice::SetTargetTexture(): a slot below kMaxTextureSlots, not the target of the open pass (@p isOpenPassTarget), one an earlier pass
    /// has written (@p written)
    [[nodiscard]] GpuValidation ValidateTargetTexture(uint32_t slot, bool isOpenPassTarget, bool written);

    /// A block for @p slot of a pipeline described by @p desc must be exactly the size the description declares
    [[nodiscard]] GpuValidation ValidateConstants(const PipelineDesc& desc, ConstantsSlot slot, size_t byteCount);

    /// A draw needs every block the pipeline declares; @p set says which slots have one
    [[nodiscard]] GpuValidation ValidateConstantsSet(const PipelineDesc& desc, const Array<bool, kConstantsSlotCount>& set);

    /// The depth clear value is 0 to 1 and a depth attachment names a texture; a pass without a color attachment has a depth one and no target
    [[nodiscard]] GpuValidation ValidatePassDesc(const PassDesc& desc);

    /// Next to a colour target the depth attachment has the size of that target
    [[nodiscard]] GpuValidation ValidateDepthSize(uint32_t depthWidth, uint32_t depthHeight, uint32_t targetWidth, uint32_t targetHeight);

    /// The geometry of IGpuDevice::SetFrameGeometry() has vertices and indices, and no more of either than a device can place with 32 bits
    [[nodiscard]] GpuValidation ValidateFrameGeometry(size_t vertexBytes, size_t indexCount);

    /// The data of IGpuDevice::AddFrameInstances(): a whole number of strides, at least one, a stride that is a multiple of 4, and no more bytes
    /// than a set of frame geometry takes
    [[nodiscard]] GpuValidation ValidateFrameInstances(size_t byteCount, uint32_t stride);

    /// IGpuDevice::SetFrameInstances() starts at an instance the block of @p instanceCount holds
    [[nodiscard]] GpuValidation ValidateFirstInstance(uint32_t firstInstance, uint32_t instanceCount);

    /// IGpuDevice::SetInstanceBuffer(): a vertex buffer, a stride that is a multiple of 4 above 0, and a first instance among the size / stride the
    /// buffer holds
    [[nodiscard]] GpuValidation ValidateInstanceBuffer(const BufferDesc& desc, uint32_t stride, uint32_t firstInstance);

    /// What a draw of @p instanceCount instances asks of the pipeline and of what is bound: with an instance layout a block of its stride
    /// (@p bound, empty for none) that holds them all from @p firstInstance; without one at most one instance
    [[nodiscard]] GpuValidation ValidateInstancedDraw(const PipelineDesc& desc, const GpuFrameInstances& bound, uint32_t firstInstance, uint32_t instanceCount);

    /// The data of IGpuDevice::AddFrameStorage(): as ValidateFrameInstances(), and no more bytes than every device shows a shader as one block
    [[nodiscard]] GpuValidation ValidateFrameStorage(size_t byteCount, uint32_t stride);

    /// A draw of a pipeline that reads storage needs a block of its stride (@p bound, empty for none); one that reads none ignores it
    [[nodiscard]] GpuValidation ValidateStorageDraw(const PipelineDesc& desc, const GpuFrameStorage& bound);

    /// The indices a draw reads lie in an index buffer of @p capacity indices
    [[nodiscard]] GpuValidation ValidateIndexRange(uint32_t indexCount, uint32_t firstIndex, uint32_t capacity);

    /// What IRenderer asks of the pixels of a texture and of its size, before a backend calls its API: pixels, and both sides from 1 to
    /// @p maxSide, the device's limit (0 where there is no device)
    [[nodiscard]] GpuValidation ValidateTexturePixels(const void* pixels, uint32_t width, uint32_t height, uint32_t maxSide);

    /// Whole pixels of a target
    struct GpuPixelRect {
        uint32_t x = 0;
        uint32_t y = 0;
        uint32_t width = 0;
        uint32_t height = 0;
    };

    /// The whole pixels @p rect touches inside a target of the given size: the scissor a device is given. Nothing when the rect covers no pixel
    /// of it, a rect that is not a number included.
    [[nodiscard]] Optional<GpuPixelRect> ScissorInTarget(const Rect& rect, uint32_t width, uint32_t height);

    /// The part of @p rect inside a target of the given size: the viewport a device is given, which keeps its fractions. Nothing when no area is
    /// left, a rect that is not a number included.
    [[nodiscard]] Optional<Rect> ViewportInTarget(const Rect& rect, uint32_t width, uint32_t height);

}  // namespace BECore
