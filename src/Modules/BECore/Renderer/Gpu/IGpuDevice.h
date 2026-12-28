#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Gpu/IGpuBuffer.h>
#include <BECore/Renderer/Gpu/IGpuDepthTexture.h>
#include <BECore/Renderer/Gpu/IGpuPipeline.h>
#include <BECore/Renderer/TextureSampling.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    class ITexture;

    /**
     * @brief What a backend implements for the one 3D renderer above it (Renderer3D): resources, and commands recorded into passes.
     *
     * The device only carries out descriptions: it has no scene, no material and no camera. Main thread only, and the recording calls
     * (BeginPass() to EndPass()) are made between BeginFrame() and EndFrame() of the owning IRenderer. Textures stay ITexture, made by
     * IRenderer::CreateTexture().
     *
     * **Constants.** A draw reads two blocks, ConstantsSlot::Frame and ConstantsSlot::Draw. Each is at most MaxConstantsBytes() of its slot and
     * a multiple of kConstantsAlignment; the pipeline declares the size of each, and SetConstants() takes exactly that many bytes. Constants live until the pass
     * ends or the next SetPipeline() (the layouts of two pipelines may differ), and a draw needs every declared block set.
     *
     * **Instances.** A pipeline with an instance layout reads a second vertex buffer, one element per instance. It is a block of
     * AddFrameInstances() that SetFrameInstances() binds (added once, bound in every later pass of its frame), or a vertex buffer of
     * CreateBuffer() that SetInstanceBuffer() binds, in any pass of any later frame: for instances that do not change. A draw takes no base
     * instance (WebGL2 has none): where it starts is part of the bind (ValidateInstancedDraw()).
     *
     * **Frame storage.** A pipeline with a storageStride reads an array of such elements in its vertex stage, from a block of
     * AddFrameStorage() that SetFrameStorage() binds. A block is added once and may be bound in every later pass of its frame; the shader reads
     * it from its element 0, so a draw that wants a part of it says where in its instance data.
     *
     * **Conventions.** Front faces are counter-clockwise as seen from the camera; clip space has depth 0 to 1 and Y up (the Vulkan backend flips
     * the viewport, no matrix has a variant per backend); the viewport and the scissor default to the whole target at the start of a pass.
     *
     * **Errors.** A call that breaks the contract (a draw without a pipeline, a block of the wrong size, a pipeline for other
     * attachments or for another colour format) is dropped and reported in the backend's log; GpuValidation.h holds the rules of the
     * descriptions and GpuPassRecorder those of the recording calls. A refused call leaves what was bound as it was. A bind of frame data that
     * fails for lack of memory (SetConstants(), SetFrameGeometry()) gives up what it was to replace, so a later draw is dropped instead of
     * reading older data. In a frame the renderer skips (a minimized window) the recording calls do nothing and say nothing.
     *
     * **Lifetime.** A caller may hold the device and its resources after the renderer's Destroy(): they make and record nothing from then on.
     */
    class IGpuDevice : public RefCounted {
    public:
        ~IGpuDevice() override = default;

        /// A buffer of @p desc.size bytes holding @p initial (at most that many, the rest zero). Empty when the backend fails or the size is zero.
        [[nodiscard]] virtual IntrusivePtr<IGpuBuffer> CreateBuffer(const BufferDesc& desc, Span<const std::byte> initial) = 0;

        /// A pipeline of @p desc, or why not: a description that ValidatePipelineDesc() refuses, a shader the backend does not have
        [[nodiscard]] virtual std::expected<IntrusivePtr<IGpuPipeline>, String> CreatePipeline(const PipelineDesc& desc) = 0;

        /// A depth attachment of the given size in pixels (DepthFormat::Depth32Float). Empty for a zero size or when the backend fails.
        [[nodiscard]] virtual IntrusivePtr<IGpuDepthTexture> CreateDepthTexture(uint32_t width, uint32_t height) = 0;

        /// Whether a pipeline and a target of @p format can be made: Output always, the other formats where the device has them
        /// (IRenderer::CreateColorTarget() gives none and CreatePipeline() refuses a pipeline for one the device lacks)
        [[nodiscard]] virtual bool SupportsColorFormat(ColorFormat format) const = 0;

        /// Opens a pass; no pass may be open. Clears or loads the attachments as @p desc says; a load of an attachment nothing has written clears
        /// it. The renderer draws nothing in 2D between this and EndPass(); after it the 2D draws go on into the output they were drawing into.
        /// A depth-only pass (PassDesc::colorAttachment false) writes its depth texture and leaves every color image as it was.
        virtual void BeginPass(const PassDesc& desc) = 0;
        virtual void EndPass() = 0;

        /// Copies per-instance data, elements @p stride bytes apart, into memory of the device that lives for this frame: valid inside a pass or
        /// outside one, between BeginFrame() and EndFrame() of the renderer. Every call has memory of its own, which the device keeps for later
        /// frames, so a steady frame makes none. The bytes count as geometry upload, once. Empty without a word in a skipped frame, empty and
        /// logged when the memory cannot be had, empty and reported for data ValidateFrameInstances() refuses.
        [[nodiscard]] virtual GpuFrameInstances AddFrameInstances(Span<const std::byte> bytes, uint32_t stride) = 0;

        /// AddFrameInstances() for a storage block, with its lifetime, memory, counting and answers; ValidateFrameStorage() has the data rules
        [[nodiscard]] virtual GpuFrameStorage AddFrameStorage(Span<const std::byte> bytes, uint32_t stride) = 0;

        // The calls below are valid inside a pass.
        virtual void SetPipeline(IGpuPipeline& pipeline) = 0;
        virtual void SetVertexBuffer(IGpuBuffer& buffer) = 0;
        virtual void SetIndexBuffer(IGpuBuffer& buffer, IndexType type) = 0;
        /// Geometry that lives for this frame, without a buffer of the caller: @p vertices and the 32-bit @p indices are copied and bound in
        /// place of a vertex and an index buffer, until the pass ends or the next call that binds that kind; DrawIndexed() reads within
        /// @p indices. Every call has memory of its own, which the device keeps for later frames. Refused and reported
        /// (ValidateFrameGeometry()): no vertices or no indices.
        virtual void SetFrameGeometry(Span<const std::byte> vertices, Span<const uint32_t> indices) = 0;
        /// Binds the instances of @p instances from @p firstInstance on, until the pass ends or the next call; SetPipeline() keeps them. An empty
        /// block gives up what was bound. Refused and reported: a block of an earlier frame, a first instance the block does not hold.
        virtual void SetFrameInstances(const GpuFrameInstances& instances, uint32_t firstInstance) = 0;
        /// Binds @p buffer, a vertex buffer of this device, as the instances from @p firstInstance on, elements @p stride bytes apart: it holds
        /// size / stride of them. The binding is that of SetFrameInstances() and lasts as long: the later call of the two wins. The caller may
        /// release the buffer at any time after the call. Refused and reported (ValidateInstanceBuffer(), a buffer of another device), which
        /// leaves the binding as it was.
        virtual void SetInstanceBuffer(IGpuBuffer& buffer, uint32_t stride, uint32_t firstInstance) = 0;
        /// Binds @p storage for the vertex stage, until the pass ends or the next call; SetPipeline() keeps it. An empty block gives up what was
        /// bound. Refused and reported: a block of an earlier frame. A draw whose pipeline reads storage needs a block of that stride
        /// (ValidateStorageDraw()).
        virtual void SetFrameStorage(const GpuFrameStorage& storage) = 0;
        /// Binds @p texture to @p slot (below kMaxTextureSlots), read as @p sampling says; it stays bound until replaced or the pass ends.
        /// Filtering is linear and between mip levels. An anisotropy past GetMaxAnisotropy() is lowered to it (ClampAnisotropy()).
        /// The sampling is the binding's alone: SetDepthTexture() and SetTargetTexture() take none, and a depth or target texture is read
        /// through its own sampler whatever an earlier call left in the slot.
        /// An implementer says `using IGpuDevice::SetTexture;`, or its override hides the form below
        virtual void SetTexture(uint32_t slot, ITexture& texture, const TextureSampling& sampling) = 0;
        /// SetTexture() with the default sampling: clamped to the edge, without anisotropy
        void SetTexture(uint32_t slot, ITexture& texture) {
            SetTexture(slot, texture, TextureSampling{});
        }
        /// The highest anisotropy level the device samples at; 1 means it has none. At most kMaxTextureAnisotropy
        [[nodiscard]] virtual uint32_t GetMaxAnisotropy() const = 0;
        /// Binds what an earlier pass wrote into @p texture to @p slot, the slots of SetTexture(): the later call owns the slot, and the binding
        /// lasts as long. The shader reads the stored depth in `.r` through a nearest, clamp-to-edge sampler that compares nothing. Dropped and
        /// reported: a texture no earlier pass has written, and the depth attachment of the open pass.
        virtual void SetDepthTexture(uint32_t slot, IGpuDepthTexture& texture) = 0;
        /// Binds what an earlier pass wrote into @p target to @p slot, the slots of SetTexture(): the later call owns the slot, and the binding
        /// lasts as long. The shader reads the colour as it is stored (linear for Rgba16Float) through a linear, clamp-to-edge sampler. Dropped and
        /// reported (ValidateTargetTexture()): a target no earlier pass has written, and the target of the open pass.
        virtual void SetTargetTexture(uint32_t slot, IRenderTarget& target) = 0;
        virtual void SetConstants(ConstantsSlot slot, Span<const std::byte> bytes) = 0;
        /// In pixels of the target, depth range 0 to 1
        virtual void SetViewport(const Rect& rect) = 0;
        virtual void SetScissor(const Rect& rect) = 0;
        /// Draws @p instanceCount instances of the triangles of the bound pipeline and buffers. @p firstIndex is in indices (not bytes),
        /// @p vertexOffset is added to every index. Dropped and reported: a draw that leaves a texture slot bound to nothing, for every slot
        /// the pipeline's shader declares, whether or not an `if` of the shader would read it. A draw that shows nothing (no index, no instance,
        /// a viewport or a scissor without a pixel of the target) is neither recorded nor counted, and is no error.
        virtual void DrawIndexedInstanced(uint32_t indexCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t instanceCount) = 0;
        /// DrawIndexedInstanced() of one instance
        void DrawIndexed(uint32_t indexCount, uint32_t firstIndex, int32_t vertexOffset) {
            DrawIndexedInstanced(indexCount, firstIndex, vertexOffset, 1);
        }
    };

}  // namespace BECore
