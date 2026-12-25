#pragma once

#include <BECore/Math/Vec4.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/PassKey.h>
#include <CoreSdlGpu/SdlGpuBuffer.h>
#include <CoreSdlGpu/SdlGpuDepthTexture.h>
#include <CoreSdlGpu/SdlGpuDriver.h>
#include <CoreSdlGpu/SdlGpuFrameGeometry.h>
#include <CoreSdlGpu/SdlGpuPipeline.h>
#include <CoreSdlGpu/SdlGpuRenderTarget.h>
#include <CoreSdlGpu/SdlGpuTexture.h>
#include <cstdint>

struct SDL_GPUBuffer;
struct SDL_GPUCommandBuffer;
struct SDL_GPUDevice;
struct SDL_GPURenderPass;
struct SDL_GPUSampler;
struct SDL_GPUTexture;

namespace BECore {

    class SdlGpuRendererBackend;

    /// The colour attachment a pass opens
    struct SdlGpuColorTarget {
        SDL_GPUTexture* texture = nullptr;
        /// Null for the back buffer
        SdlGpuRenderTarget* renderTarget = nullptr;
        uint32_t width = 0;
        uint32_t height = 0;
        /// What the pass does, which is not what its description asks when nothing has written the texture
        PassLoadOp loadOp = PassLoadOp::Clear;
        Vec4 clearColor;  ///< linear
    };

    /// Closed: no pass. Skipped: a pass of a frame without a command buffer, which records nothing and says nothing. In2DPass: inside
    /// RecordInto2DPass()
    CORE_ENUM(SdlGpuPassState, uint8_t, Closed, Recording, Skipped, In2DPass)

    /// The kinds of broken calls: each is logged once, so a frame loop with a bug does not flood the log
    CORE_ENUM(SdlGpuFault, uint8_t, PassOrder, Pass, Pipeline, Buffer, Texture, Constants, Draw)

    /**
     * IGpuDevice of a started SdlGpuRendererBackend: it records the passes and the 2D draws into the command buffer of the frame.
     *
     * Every rule of a call is checked here before SDL is called, which would end the process instead of answering. A call that breaks the
     * contract is dropped and logged once per SdlGpuFault; so are a draw without a texture the shader reads, an index range past the buffer and a
     * resource of another device. After the backend's Destroy() the device makes and records nothing.
     */
    class SdlGpuDevice final : public IGpuDevice {
    public:
        /// @p objects owns what the resources hold; it, @p backend and @p device are alive until Destroy()
        [[nodiscard]] bool Initialize(SdlGpuRendererBackend& backend, SDL_GPUDevice& device, SdlGpuDriver driver, SdlGpuObjects& objects);

        /// Ends a pass still open and releases the samplers. Safe to repeat
        void Destroy();

        /// A new frame has its command buffer
        void BeginFrame();
        /// The frame ends: a pass still open is reported and ended
        void ClosePassAtPresent();
        /// Called right before the frame's command buffer is submitted: hands the GPU the frame geometry, the instances and the storage blocks
        /// that its draws read
        void SubmitFrameGeometry() {
            _frameGeometry.Submit();
        }
        /// The bytes of the buffers behind SetFrameGeometry(), AddFrameInstances() and AddFrameStorage()
        [[nodiscard]] uint64_t GetFrameGeometryCapacity() const {
            return _frameGeometry.GetCapacity();
        }
        /// Calls @p record while the recording calls go into @p renderPass, the 2D pass the backend has open in @p commands over a target of
        /// @p width x @p height pixels: the way in of the 2D path (GpuPainter2D). It is no pass of the device, so IsPassOpen() stays false, and
        /// its draws are not counted: the renderer counted the batch. @p newPass: it is not the pass of the call before, or something else
        /// recorded into it since; then nothing counts as bound
        void RecordInto2DPass(PassKey<SdlGpuRendererBackend>, SDL_GPUCommandBuffer& commands, SDL_GPURenderPass& renderPass, uint32_t width, uint32_t height, bool newPass, FunctionRef<void()> record);
        /// A pass of the device is recording, so no other pass can begin
        [[nodiscard]] bool IsPassOpen() const {
            return _pass == SdlGpuPassState::Recording;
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
            // SDL names no limit of its device: its Vulkan driver refuses one without anisotropy, and Metal always has this much
            return kMaxTextureAnisotropy;
        }
        void SetDepthTexture(uint32_t slot, IGpuDepthTexture& texture) override;
        void SetTargetTexture(uint32_t slot, IRenderTarget& target) override;
        void SetConstants(ConstantsSlot slot, Span<const std::byte> bytes) override;
        void SetViewport(const Rect& rect) override;
        void SetScissor(const Rect& rect) override;
        void DrawIndexedInstanced(uint32_t indexCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t instanceCount) override;

    private:
        /// Where a block of AddFrameInstances() lies
        struct InstanceBlock {
            GpuFrameInstances handle;  ///< as it was given out
            SdlGpuFrameGeometry::InstanceRange range;
        };

        /// Where a block of AddFrameStorage() lies
        struct StorageBlock {
            GpuFrameStorage handle;  ///< as it was given out
            SDL_GPUBuffer* buffer = nullptr;
        };

        /// What the open pass has bound
        struct Bound {
            IntrusivePtr<SdlGpuPipeline> pipeline;
            Array<bool, kConstantsSlotCount> constantsSet{};
            // A slot holds one of the three
            Array<IntrusivePtr<SdlGpuTexture>, kMaxTextureSlots> textures;
            Array<IntrusivePtr<SdlGpuDepthTexture>, kMaxTextureSlots> depthTextures;
            Array<IntrusivePtr<SdlGpuRenderTarget>, kMaxTextureSlots> targetTextures;
            Array<SDL_GPUSampler*, kMaxTextureSlots> samplers{};  // of the slots that hold one of textures
            SDL_GPUBuffer* vertexBuffer = nullptr;
            // The caller's buffer behind vertexBuffer, empty over the frame geometry: BindInstances() binds the pointer again at the draw
            IntrusivePtr<IGpuBuffer> heldVertexBuffer;
            uint32_t vertexOffset = 0;    // bytes
            uint32_t indexCapacity = 0;   // in indices, 0 without an index buffer
            GpuFrameInstances instances;  // empty without one
            uint32_t firstInstance = 0;
            SDL_GPUBuffer* instanceBuffer = nullptr;
            uint32_t instanceOffset = 0;  // bytes, of the first instance
            // The caller's buffer behind instanceBuffer, empty over a frame block
            IntrusivePtr<IGpuBuffer> heldInstanceBuffer;
            // The instances are bound at the draw, together with the vertices
            bool staleInstances = false;
            GpuFrameStorage storage;  // empty without one
            SDL_GPUBuffer* storageBuffer = nullptr;
            // Bound at the draw, and again after a pipeline change: on Metal the uniforms of another pipeline may have taken its place
            bool staleStorage = false;
            // SDL forgets the textures of a pipeline bound before, so they are bound at the draw
            bool staleTextures = true;
        };

        void Report(SdlGpuFault fault, StringView reason);
        // True in a pass that records, the 2D one included; outside any pass the call is reported
        [[nodiscard]] bool RequirePass(StringView call);
        // False and reported for a slot past the last one
        [[nodiscard]] bool CheckSlot(uint32_t slot);
        [[nodiscard]] bool HasAllInputs();
        // Binds @p buffer for the vertices, from the byte @p offset on
        void BindVertices(SDL_GPUBuffer* buffer, uint32_t offset);
        void BindInstances();
        void BindStorage();
        void BindTextures();
        // The sampler of @p sampling, made at its first use; null when SDL makes none
        [[nodiscard]] SDL_GPUSampler* FindTextureSampler(const TextureSampling& sampling);

        // Every pair of wrap modes at every anisotropy level
        static constexpr size_t kWrapCount = EnumUtils<TextureWrap>::Count();
        static constexpr size_t kTextureSamplerCount = kWrapCount * kWrapCount * kMaxTextureAnisotropy;

        SdlGpuRendererBackend* _backend = nullptr;  // null before Initialize() and after Destroy()
        SDL_GPUDevice* _device = nullptr;
        SdlGpuObjects* _objects = nullptr;
        SdlGpuDriver _driver = SdlGpuDriver::Metal;
        // By wrap U, wrap V and level; the first is that of the default sampling, made at Initialize()
        Array<SDL_GPUSampler*, kTextureSamplerCount> _textureSamplers{};
        SDL_GPUSampler* _depthSampler = nullptr;
        SdlGpuFrameGeometry _frameGeometry;
        Vector<InstanceBlock> _instanceBlocks;  // of the frame being recorded
        Vector<StorageBlock> _storageBlocks;    // the same
        uint64_t _frame = 0;                    // counts BeginFrame(), which dates a block

        SdlGpuPassState _pass = SdlGpuPassState::Closed;
        // Of the open pass
        SDL_GPUCommandBuffer* _commands = nullptr;
        SDL_GPURenderPass* _renderPass = nullptr;
        uint32_t _targetWidth = 0;
        uint32_t _targetHeight = 0;
        bool _passHasColor = false;
        // The format of the colour attachment of the open pass: Output for the back buffer and for the 2D path
        ColorFormat _passColorFormat = ColorFormat::Output;
        // The render target the open pass draws into, null for the back buffer. Compared with, never read through
        const SdlGpuRenderTarget* _passTarget = nullptr;
        SdlGpuDepthTexture* _passDepth = nullptr;  // compared, never read
        bool _viewportEmpty = false;
        bool _scissorEmpty = false;
        Bound _bound;

        uint32_t _reportedFaults = 0;  // a bit per SdlGpuFault
    };

}  // namespace BECore
