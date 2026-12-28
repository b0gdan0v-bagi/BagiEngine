#pragma once

#include <BECore/Math/Vec4.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/GpuPassRecorder.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/PassKey.h>
#include <CoreWebGpu/WebGpuBindings.h>
#include <CoreWebGpu/WebGpuBuffer.h>
#include <CoreWebGpu/WebGpuDepthTexture.h>
#include <CoreWebGpu/WebGpuObjects.h>
#include <CoreWebGpu/WebGpuPipeline.h>
#include <CoreWebGpu/WebGpuRenderTarget.h>
#include <CoreWebGpu/WebGpuRing.h>
#include <CoreWebGpu/WebGpuTexture.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class WebGpuRendererBackend;

    /// The colour attachment a pass opens
    struct WebGpuColorTarget {
        WGPUTextureView view = nullptr;
        /// Null for the back buffer
        WebGpuRenderTarget* renderTarget = nullptr;
        uint32_t width = 0;
        uint32_t height = 0;
        /// What the pass does, which is not what its description asks when nothing has written the attachment
        PassLoadOp loadOp = PassLoadOp::Clear;
        Vec4 clearColor;  ///< linear
    };

    /**
     * IGpuDevice of a started WebGpuRendererBackend. A pass is a render pass of the frame's command encoder; constants, frame geometry,
     * instance blocks and storage blocks go into rings that are written before the frame is submitted (UploadFrameData()).
     *
     * Every rule of a call is checked before the API: the browser reports a bad call later, drops the whole submit with it and fails the
     * test run. The rules are GpuPassRecorder's, and the device adds those that need a WebGPU object, such as a resource of another device.
     * After the backend's Destroy() the device makes and records nothing.
     */
    class WebGpuDevice final : public IGpuDevice {
    public:
        WebGpuDevice();

        /// @p backend and @p device are alive until Destroy(); @p resources owns the textures of what the device makes
        void Initialize(WebGpuRendererBackend& backend, WebGpuResources& resources, WGPUDevice device, const WGPULimits& limits);

        /// Drops a pass still open and releases what the device made. Safe to repeat
        void Destroy();

        /// A new frame
        void BeginFrame();
        /// The frame ends: a pass still open is reported and ended
        void ClosePassAtPresent();
        /// Writes the constants and the geometry of the frame, before its commands are submitted
        void UploadFrameData(WGPUQueue queue);
        /// Calls @p record while the recording calls go into @p pass, a pass of @p width x @p height pixels in the format of the output: the
        /// way in of the 2D path (GpuPainter2D). It is no pass of the device, so IsPassOpen() stays false, and its draws are not counted: the
        /// renderer counted the batch. @p newPass: it is not the pass of the call before; then nothing counts as bound
        void RecordInto2DPass(PassKey<WebGpuRendererBackend>, WGPURenderPassEncoder pass, uint32_t width, uint32_t height, bool newPass, FunctionRef<void()> record);
        /// A pass of the device is recording
        [[nodiscard]] bool IsPassOpen() const {
            return _recorder.IsRecording();
        }
        /// The bytes of the buffers behind SetFrameGeometry()
        [[nodiscard]] uint64_t GetFrameGeometryCapacity() const {
            return _geometry.GetCapacity();
        }
        /// The bytes of the buffers behind AddFrameStorage()
        [[nodiscard]] uint64_t GetFrameStorageCapacity() const {
            return _storage.GetCapacity();
        }

        IntrusivePtr<IGpuBuffer> CreateBuffer(const BufferDesc& desc, Span<const std::byte> initial) override;
        std::expected<IntrusivePtr<IGpuPipeline>, String> CreatePipeline(const PipelineDesc& desc) override;
        IntrusivePtr<IGpuDepthTexture> CreateDepthTexture(uint32_t width, uint32_t height) override;

        GpuFrameInstances AddFrameInstances(Span<const std::byte> bytes, uint32_t stride) override;
        GpuFrameStorage AddFrameStorage(Span<const std::byte> bytes, uint32_t stride) override;

        bool SupportsColorFormat(ColorFormat format) const override;
        void BeginPass(const PassDesc& desc) override;
        void EndPass() override;
        void SetPipeline(IGpuPipeline& pipeline) override;
        void SetVertexBuffer(IGpuBuffer& buffer) override;
        void SetIndexBuffer(IGpuBuffer& buffer, IndexType type) override;
        void SetFrameGeometry(Span<const std::byte> vertices, Span<const uint32_t> indices) override;
        void SetFrameInstances(const GpuFrameInstances& instances, uint32_t firstInstance) override;
        void SetInstanceBuffer(IGpuBuffer& buffer, uint32_t stride, uint32_t firstInstance) override;
        void SetFrameStorage(const GpuFrameStorage& storage) override;
        using IGpuDevice::SetTexture;
        void SetTexture(uint32_t slot, ITexture& texture, const TextureSampling& sampling) override;
        uint32_t GetMaxAnisotropy() const override {
            return kMaxTextureAnisotropy;  // every WebGPU device samples up to it: the API has no smaller limit to ask about
        }
        void SetDepthTexture(uint32_t slot, IGpuDepthTexture& texture) override;
        void SetTargetTexture(uint32_t slot, IRenderTarget& target) override;
        void SetConstants(ConstantsSlot slot, Span<const std::byte> bytes) override;
        void SetViewport(const Rect& rect) override;
        void SetScissor(const Rect& rect) override;
        void DrawIndexedInstanced(uint32_t indexCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t instanceCount) override;

    private:
        /// What the open pass has bound; it goes into the encoder at the draw
        struct Bound {
            IntrusivePtr<WebGpuPipeline> pipeline;
            Array<WebGpuRingRange, kConstantsSlotCount> constants{};
            // A slot has a texture, a depth texture or a render target, the one set last
            Array<IntrusivePtr<WebGpuTexture>, kMaxTextureSlots> textures;
            Array<IntrusivePtr<WebGpuDepthTexture>, kMaxTextureSlots> depthTextures;
            Array<IntrusivePtr<WebGpuRenderTarget>, kMaxTextureSlots> targetTextures;
            Array<TextureSampling, kMaxTextureSlots> samplings{};  // of the slots that hold a texture, at a level the device has
            WebGpuRingRange storageRange;
            uint64_t storageBindingBytes = 0;  // what the shader is shown from the block's start
            WGPUBuffer instanceBuffer = nullptr;
            uint64_t instanceOffset = 0;  // bytes, of the first instance
            uint64_t instanceBytes = 0;   // from the first instance to the end of the block
            WGPUBuffer vertexBuffer = nullptr;
            uint64_t vertexOffset = 0;  // bytes
            uint64_t vertexBytes = 0;
            WGPUBuffer indexBuffer = nullptr;
            uint64_t indexOffset = 0;  // bytes
            uint64_t indexBytes = 0;
            IndexType indexType = IndexType::Uint16;
            // What the handles above are of when they are a caller's buffers, which may be let go of before the draw
            IntrusivePtr<WebGpuBuffer> heldVertices;
            IntrusivePtr<WebGpuBuffer> heldIndices;
            IntrusivePtr<WebGpuBuffer> heldInstances;
        };

        struct StorageBlock {
            WebGpuRingRange range;
            uint64_t bindingBytes = 0;
        };

        // Leaves @p slot with nothing bound, for what is set there next
        void ClearSlot(uint32_t slot);
        // The buffer of @p buffer when it is one of this device, else null and @p refusal reported
        [[nodiscard]] WebGpuBuffer* FindBuffer(IGpuBuffer& buffer, StringView refusal);
        void BindForDraw();

        uint64_t _id = 0;                           // what a buffer and a pipeline are told apart by from those of another device
        WebGpuRendererBackend* _backend = nullptr;  // null before Initialize() and after Destroy()
        WebGpuResources* _resources = nullptr;
        WGPUDevice _device = nullptr;
        uint32_t _maxTextureSide = 0;
        uint64_t _maxBufferBytes = 0;
        WebGpuBindings _bindings;
        WebGpuRing _constants;
        WebGpuRing _geometry;                     // the vertices and indices of SetFrameGeometry() and the blocks of AddFrameInstances()
        Vector<WebGpuRingRange> _instanceBlocks;  // of this frame, by the index of their handle
        WebGpuRing _storage;
        Vector<StorageBlock> _storageBlocks;  // the same

        GpuFaultLog _faults{"WebGpuDevice"};
        GpuPassRecorder _recorder{_faults};
        // Of the open pass
        WebGpuRenderPassPtr _ownPass;  // of BeginPass(), null in the 2D pass
        WGPURenderPassEncoder _encoder = nullptr;
        // Both attachments are held until the pass ends, so that a release inside it takes effect after it. Null without a depth attachment, and
        // for the back buffer or a depth-only pass
        IntrusivePtr<WebGpuDepthTexture> _passDepth;
        IntrusivePtr<WebGpuRenderTarget> _passTarget;
        Bound _bound;
    };

}  // namespace BECore
