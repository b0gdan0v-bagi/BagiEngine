#pragma once

#include <BECore/Math/Vec4.h>
#include <BECore/Renderer/Gpu/GpuPassRecorder.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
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

    /**
     * IGpuDevice of a started SdlGpuRendererBackend: it records the passes and the 2D draws into the command buffer of the frame.
     *
     * Every rule of a call is checked (GpuPassRecorder, and here whose a resource is) before SDL is called, which would end the process instead
     * of answering. A call that breaks the contract is dropped and logged once per GpuFault; so are a draw without a texture the shader reads, an
     * index range past the buffer and a resource of another device. After the backend's Destroy() the device makes and records nothing.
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
            return _recorder.IsRecording();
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
        /// The SDL objects the open pass has bound
        struct Bound {
            IntrusivePtr<SdlGpuPipeline> pipeline;
            // A slot holds one of the three
            Array<IntrusivePtr<SdlGpuTexture>, kMaxTextureSlots> textures;
            Array<IntrusivePtr<SdlGpuDepthTexture>, kMaxTextureSlots> depthTextures;
            Array<IntrusivePtr<SdlGpuRenderTarget>, kMaxTextureSlots> targetTextures;
            Array<SDL_GPUSampler*, kMaxTextureSlots> samplers{};  // of the slots that hold one of textures
            SDL_GPUBuffer* vertexBuffer = nullptr;
            // The caller's buffer behind vertexBuffer, empty over the frame geometry: BindInstances() binds the pointer again at the draw
            IntrusivePtr<IGpuBuffer> heldVertexBuffer;
            uint32_t vertexOffset = 0;  // bytes
            SDL_GPUBuffer* instanceBuffer = nullptr;
            uint32_t instanceOffset = 0;  // bytes, of the first instance
            // The caller's buffer behind instanceBuffer, empty over a frame block
            IntrusivePtr<IGpuBuffer> heldInstanceBuffer;
            // The instances are bound at the draw, together with the vertices
            bool staleInstances = false;
            SDL_GPUBuffer* storageBuffer = nullptr;
            // Bound at the draw, and again after a pipeline change: on Metal the uniforms of another pipeline may have taken its place
            bool staleStorage = false;
            // SDL forgets the textures of a pipeline bound before, so they are bound at the draw
            bool staleTextures = true;
        };

        // Binds @p buffer for the vertices, from the byte @p offset on
        void BindVertices(SDL_GPUBuffer* buffer, uint32_t offset);
        void BindInstances();
        void BindStorage();
        void BindTextures();
        // The sampler of @p sampling, made at its first use; null when SDL makes none
        [[nodiscard]] SDL_GPUSampler* FindTextureSampler(const TextureSampling& sampling);

        SdlGpuRendererBackend* _backend = nullptr;  // null before Initialize() and after Destroy()
        SDL_GPUDevice* _device = nullptr;
        SdlGpuObjects* _objects = nullptr;
        SdlGpuDriver _driver = SdlGpuDriver::Metal;
        // By TextureSamplingIndex(); the first, of the default sampling, is made at Initialize()
        Array<SDL_GPUSampler*, kTextureSamplingCount> _textureSamplers{};
        SDL_GPUSampler* _depthSampler = nullptr;
        SdlGpuFrameGeometry _frameGeometry;
        Vector<SdlGpuFrameGeometry::InstanceRange> _instanceBlocks;  // of the frame being recorded, by the index of its handle
        Vector<SDL_GPUBuffer*> _storageBlocks;                       // the same

        GpuFaultLog _faults{"SdlGpuDevice"};
        GpuPassRecorder _recorder{_faults};
        // Of the open pass
        SDL_GPUCommandBuffer* _commands = nullptr;
        SDL_GPURenderPass* _renderPass = nullptr;
        Bound _bound;
    };

}  // namespace BECore
