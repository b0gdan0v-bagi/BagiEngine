#pragma once

#include <BECore/Math/Vec4.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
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

    /// Closed: no pass. Skipped: a pass outside a frame, which records nothing and says nothing. In2DPass: inside RecordInto2DPass()
    CORE_ENUM(WebGpuPassState, uint8_t, Closed, Recording, Skipped, In2DPass)

    /// The kinds of broken calls: each is logged once, so a frame loop with a bug does not flood the log
    CORE_ENUM(WebGpuFault, uint8_t, PassOrder, Pass, Pipeline, Buffer, Texture, Constants, Draw)

    /**
     * IGpuDevice of a started WebGpuRendererBackend. A pass is a render pass of the frame's command encoder; constants, frame geometry,
     * instance blocks and storage blocks go into rings that are written before the frame is submitted (UploadFrameData()).
     *
     * Every rule of a call is checked here, before the API: the browser reports a bad call later, drops the whole submit with it and fails the
     * test run. A call that breaks the contract is dropped and logged once per WebGpuFault; so are a draw without a texture the shader reads,
     * an index range past the buffer and a resource of another device. After the backend's Destroy() the device makes and records nothing.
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
            return _pass == WebGpuPassState::Recording;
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
            Array<bool, kConstantsSlotCount> constantsSet{};
            Array<WebGpuRingRange, kConstantsSlotCount> constants{};
            // A slot has a texture, a depth texture or a render target, the one set last
            Array<IntrusivePtr<WebGpuTexture>, kMaxTextureSlots> textures;
            Array<IntrusivePtr<WebGpuDepthTexture>, kMaxTextureSlots> depthTextures;
            Array<IntrusivePtr<WebGpuRenderTarget>, kMaxTextureSlots> targetTextures;
            Array<TextureSampling, kMaxTextureSlots> samplings{};  // of the slots that hold a texture, at a level the device has
            GpuFrameStorage storage;                               // empty for none
            WebGpuRingRange storageRange;
            uint64_t storageBindingBytes = 0;  // what the shader is shown from the block's start
            GpuFrameInstances instances;       // empty for none
            uint32_t firstInstance = 0;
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
            uint32_t indexCapacity = 0;  // in indices, 0 without an index buffer
            // What the handles above are of when they are a caller's buffers, which may be let go of before the draw
            IntrusivePtr<WebGpuBuffer> heldVertices;
            IntrusivePtr<WebGpuBuffer> heldIndices;
            IntrusivePtr<WebGpuBuffer> heldInstances;
        };

        struct InstanceBlock {
            GpuFrameInstances handle;
            WebGpuRingRange range;
        };

        struct StorageBlock {
            GpuFrameStorage handle;
            WebGpuRingRange range;
            uint64_t bindingBytes = 0;
        };

        void Report(WebGpuFault fault, StringView reason);
        // True in a pass that records, the 2D one included; outside any pass the call is reported
        [[nodiscard]] bool RequirePass(StringView call);
        // False and reported for a slot past the last one
        [[nodiscard]] bool CheckSlot(uint32_t slot);
        // Leaves @p slot with nothing bound, for what is set there next
        void ClearSlot(uint32_t slot);
        [[nodiscard]] bool HasAllInputs();
        // What a pass starts with: the whole target and nothing bound
        void StartTarget(WGPURenderPassEncoder pass, uint32_t width, uint32_t height);
        // The buffer of @p buffer when it is one of this device with @p usage, else null and reported
        [[nodiscard]] WebGpuBuffer* FindBuffer(IGpuBuffer& buffer, BufferUsage usage);
        void BindForDraw();

        uint64_t _id = 0;                           // what a buffer and a pipeline are told apart by from those of another device
        WebGpuRendererBackend* _backend = nullptr;  // null before Initialize() and after Destroy()
        WebGpuResources* _resources = nullptr;
        WGPUDevice _device = nullptr;
        uint32_t _maxTextureSide = 0;
        uint64_t _maxBufferBytes = 0;
        WebGpuBindings _bindings;
        WebGpuRing _constants;
        WebGpuRing _geometry;  // the vertices and indices of SetFrameGeometry() and the blocks of AddFrameInstances()
        Vector<InstanceBlock> _instanceBlocks;
        WebGpuRing _storage;
        Vector<StorageBlock> _storageBlocks;
        uint64_t _frame = 0;

        WebGpuPassState _pass = WebGpuPassState::Closed;
        // Of the open pass
        WebGpuRenderPassPtr _ownPass;  // of BeginPass(), null in the 2D pass
        WGPURenderPassEncoder _encoder = nullptr;
        uint32_t _targetWidth = 0;
        uint32_t _targetHeight = 0;
        bool _passHasColor = false;
        // The depth attachment, null without one
        IntrusivePtr<WebGpuDepthTexture> _passDepth;
        // The render target the pass draws into, null for the back buffer and a depth-only pass; its format is what a pipeline of the pass has
        IntrusivePtr<WebGpuRenderTarget> _passTarget;
        bool _viewportEmpty = false;
        bool _scissorEmpty = false;
        Bound _bound;

        uint32_t _reportedFaults = 0;  // a bit per WebGpuFault
    };

}  // namespace BECore
