#pragma once

#include <BECore/Math/Vec4.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/PassKey.h>
#include <CoreWebGl/WebGlBuffer.h>
#include <CoreWebGl/WebGlDepthTexture.h>
#include <CoreWebGl/WebGlFrameGeometry.h>
#include <CoreWebGl/WebGlFrameStorage.h>
#include <CoreWebGl/WebGlObjects.h>
#include <CoreWebGl/WebGlPipeline.h>
#include <CoreWebGl/WebGlRenderTarget.h>
#include <CoreWebGl/WebGlTexture.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class WebGlRendererBackend;

    /// The colour attachment a pass opens
    struct WebGlColorTarget {
        uint32_t framebuffer = 0;
        /// Null for the back buffer
        WebGlRenderTarget* renderTarget = nullptr;
        uint32_t width = 0;
        uint32_t height = 0;
        /// What the pass does, which is not what its description asks when nothing has written the attachment
        PassLoadOp loadOp = PassLoadOp::Clear;
        Vec4 clearColor;  ///< linear
    };

    /// Closed: no pass. Skipped: a pass outside a frame, which records nothing and says nothing. In2DPass: inside RecordInto2DPass()
    CORE_ENUM(WebGlPassState, uint8_t, Closed, Recording, Skipped, In2DPass)

    /// The kinds of broken calls: each is logged once, so a frame loop with a bug does not flood the log
    CORE_ENUM(WebGlFault, uint8_t, PassOrder, Pass, Pipeline, Buffer, Texture, Constants, Draw)

    /**
     * IGpuDevice of a started WebGlRendererBackend. WebGL has no command buffer: a recorded call is a GL call made at once, in the order of
     * the frame.
     *
     * Every rule of a call is checked here before GL is called, which would raise an error that nobody reads. A call that breaks the
     * contract is dropped and logged once per WebGlFault; so are a draw without a texture the shader reads, an index range past the buffer
     * and a resource of another device. After the backend's Destroy() the device makes and records nothing.
     */
    class WebGlDevice final : public IGpuDevice {
    public:
        /// @p objects owns what the resources hold; it and @p backend are alive until Destroy(), and the context, which takes texture sides up
        /// to @p maxTextureSide and anisotropy levels up to @p maxAnisotropy (EnableWebGlAnisotropy()), is current
        void Initialize(WebGlRendererBackend& backend, WebGlObjects& objects, uint32_t maxTextureSide, uint32_t maxAnisotropy);

        /// Drops a pass still open and deletes what the device made, while the context is current. Safe to repeat
        void Destroy();

        /// A new frame
        void BeginFrame();
        /// The frame ends: a pass still open is reported and ended
        void ClosePassAtPresent();
        /// Calls @p record while the recording calls go into @p target, the output of the 2D draws: the way in of the 2D path
        /// (GpuPainter2D). It is no pass of the device, so IsPassOpen() stays false, and its draws are not counted: the renderer counted the
        /// batch. @p newPass: it is not the output of the call before, or something else was recorded since; then nothing counts as bound
        void RecordInto2DPass(PassKey<WebGlRendererBackend>, const WebGlColorTarget& target, bool newPass, FunctionRef<void()> record);
        /// A pass of the device is recording
        [[nodiscard]] bool IsPassOpen() const {
            return _pass == WebGlPassState::Recording;
        }
        /// The bytes of the buffers behind SetFrameGeometry() and AddFrameInstances()
        [[nodiscard]] uint64_t GetFrameGeometryCapacity() const {
            return _frameGeometry.GetCapacity();
        }
        /// The bytes of the textures behind AddFrameStorage()
        [[nodiscard]] uint64_t GetFrameStorageCapacity() const {
            return _frameStorage.GetCapacity();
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
            return _maxAnisotropy;
        }
        void SetDepthTexture(uint32_t slot, IGpuDepthTexture& texture) override;
        void SetTargetTexture(uint32_t slot, IRenderTarget& target) override;
        void SetConstants(ConstantsSlot slot, Span<const std::byte> bytes) override;
        void SetViewport(const Rect& rect) override;
        void SetScissor(const Rect& rect) override;
        void DrawIndexedInstanced(uint32_t indexCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t instanceCount) override;

    private:
        /// What the open pass has bound
        struct Bound {
            IntrusivePtr<WebGlPipeline> pipeline;
            Array<bool, kConstantsSlotCount> constantsSet{};
            // A slot has a texture, a depth texture or a render target, the one set last
            Array<IntrusivePtr<WebGlTexture>, kMaxTextureSlots> textures;
            Array<IntrusivePtr<WebGlDepthTexture>, kMaxTextureSlots> depthTextures;
            Array<IntrusivePtr<WebGlRenderTarget>, kMaxTextureSlots> targetTextures;
            Array<TextureSampling, kMaxTextureSlots> samplings{};  // of the slots that hold a texture, at a level the context has
            GpuFrameInstances instances;                           // empty for none
            uint32_t firstInstance = 0;
            uint32_t instanceBuffer = 0;
            uint32_t instanceOffset = 0;  // bytes, of the first instance
            GpuFrameStorage storage;      // empty for none
            uint32_t storageTexture = 0;
            uint32_t vertexBuffer = 0;
            uint32_t vertexOffset = 0;  // bytes
            uint32_t indexBuffer = 0;
            uint32_t indexOffset = 0;  // bytes
            IndexType indexType = IndexType::Uint16;
            uint32_t indexCapacity = 0;  // in indices, 0 without an index buffer
            // Holds what the names above are of when they are a caller's buffers: GL would lose a released one under the next draw
            IntrusivePtr<WebGlBuffer> heldVertices;
            IntrusivePtr<WebGlBuffer> heldIndices;
            IntrusivePtr<WebGlBuffer> heldInstances;
        };

        struct InstanceBlock {
            GpuFrameInstances handle;
            WebGlFrameGeometry::InstanceRange range;
        };
        struct StorageBlock {
            GpuFrameStorage handle;
            uint32_t texture = 0;
        };

        void Report(WebGlFault fault, StringView reason);
        // True in a pass that records, the 2D one included; outside any pass the call is reported
        [[nodiscard]] bool RequirePass(StringView call);
        // False and reported for a slot past the last one
        [[nodiscard]] bool CheckSlot(uint32_t slot);
        [[nodiscard]] bool HasAllInputs();
        // The viewport and the scissor of the whole target, which a pass starts with
        void StartTarget(uint32_t framebuffer, uint32_t width, uint32_t height);
        // The buffer of @p buffer when it is one of this device with @p usage, else null and reported
        [[nodiscard]] WebGlBuffer* FindBuffer(IGpuBuffer& buffer, BufferUsage usage);
        // Puts into the context what a draw reads and a creation of a resource may have moved
        void BindForDraw(int64_t vertexStart);
        // Puts @p sampler over the parameters of whatever texture @p unit holds, or takes the one there away for 0
        void BindSampler(uint32_t unit, uint32_t sampler);
        // The sampler object of @p sampling, made at its first use; 0, which is the parameters of the texture, when the context makes none
        [[nodiscard]] uint32_t FindSampler(const TextureSampling& sampling);

        WebGlRendererBackend* _backend = nullptr;  // null before Initialize() and after Destroy()
        WebGlObjects* _objects = nullptr;
        uint32_t _maxTextureSide = 0;
        uint32_t _maxAnisotropy = 1;
        WebGlFrameGeometry _frameGeometry;
        WebGlFrameStorage _frameStorage;
        // The blocks handed out in this frame, by the index in their handle
        Vector<InstanceBlock> _instanceBlocks;
        Vector<StorageBlock> _storageBlocks;
        uint64_t _frame = 0;  // what a handle is told apart by from one of an earlier frame
        // The framebuffer of the depth-only passes: no colour attachment, nothing drawn or read
        uint32_t _depthFramebuffer = 0;
        // A bit per texture unit a draw has bound a depth texture or a render target to, which EndPass() unbinds
        uint32_t _sampledUnits = 0;
        // By TextureSamplingIndex(). The default sampling has none: it is the parameters every texture is made with
        Array<uint32_t, kTextureSamplingCount> _samplers{};
        // A bit per texture unit that holds a sampler object, which EndPass() unbinds: it would override the parameters of a texture that
        // ImGui or the present puts there
        uint32_t _samplerUnits = 0;
        uint32_t _vertexArray = 0;
        // A bit per attribute location that is enabled in _vertexArray
        uint32_t _enabledAttributes = 0;
        // A uniform buffer per constant slot
        Array<uint32_t, kConstantsSlotCount> _constants{};

        WebGlPassState _pass = WebGlPassState::Closed;
        // Of the open pass
        uint32_t _framebuffer = 0;
        uint32_t _targetWidth = 0;
        uint32_t _targetHeight = 0;
        bool _passHasColor = false;
        // The depth attachment, null without one. Held: GL would detach a released one from under the draws
        IntrusivePtr<WebGlDepthTexture> _passDepth;
        // The render target the pass draws into, null for the back buffer and a depth-only pass; its format is what a pipeline of the pass has
        IntrusivePtr<WebGlRenderTarget> _passTarget;
        bool _viewportEmpty = false;
        bool _scissorEmpty = false;
        Bound _bound;

        uint32_t _reportedFaults = 0;  // a bit per WebGlFault
    };

}  // namespace BECore
