#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/PassKey.h>
#include <CoreVulkan/Gpu/VulkanGpuDepthTexture.h>
#include <CoreVulkan/Gpu/VulkanGpuFrameSets.h>
#include <CoreVulkan/Gpu/VulkanGpuPipeline.h>
#include <CoreVulkan/Gpu/VulkanGpuResources.h>
#include <CoreVulkan/Gpu/VulkanGpuUniformRing.h>
#include <CoreVulkan/VulkanGeometryBuffer.h>
#include <CoreVulkan/VulkanTexture.h>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <vulkan/vulkan.h>

namespace BECore {

    class VulkanRendererBackend;
    class VulkanRenderTarget;

    /// The pass of a VulkanGpuDevice. Closed: no pass. Skipped: a pass of a frame that records nothing. In2DPass: inside RecordInto2DPass()
    CORE_ENUM(VulkanGpuPassState, uint8_t, Closed, Recording, Skipped, In2DPass)

    /// The kinds of calls a VulkanGpuDevice drops, each logged once
    CORE_ENUM(VulkanGpuFault, uint8_t, PassOrder, Pass, Pipeline, Buffer, Texture, Constants, Draw)

    /// The colour attachment a pass of the device draws into, as the backend resolves it for a PassDesc. A depth-only pass has none: only the
    /// command buffer is set, and the device takes the extent from the depth texture
    struct VulkanGpuTarget {
        VkCommandBuffer commandBuffer = VK_NULL_HANDLE;  ///< of the frame
        VulkanRenderTarget* renderTarget = nullptr;      ///< null for the back buffer
        VkImageView colorView = VK_NULL_HANDLE;          ///< null for a depth-only pass
        VkExtent2D extent = {};
        PassLoadOp colorLoadOp = PassLoadOp::Clear;               ///< what the content of the image allows of the one asked for
        VkImageLayout initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;  ///< of the image when the pass begins
        VkImageLayout finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkClearColorValue clearColor = {};
    };

    /**
     * IGpuDevice of the Vulkan backend: its resources (VulkanGpuResources) and the recording of passes into the frame's command buffer. The
     * backend makes it, tells it about its frames and destroys it; a caller may hold it for longer, and then it makes nothing and records
     * nothing.
     *
     * A call that breaks a rule is dropped and logged, once for each kind of fault. The calls of a skipped frame are dropped without a word.
     * Main thread only; a steady frame allocates nothing.
     */
    class VulkanGpuDevice final : public IGpuDevice {
    public:
        /// @p backend and what @p setup borrows are alive until Destroy(). False (logged) when the shared objects cannot be made
        [[nodiscard]] bool Initialize(VulkanRendererBackend& backend, const VulkanGpuResources::Setup& setup);
        /// The GPU must be idle. Safe to repeat
        void Destroy();

        /// The fence of @p slot was waited on and the frame is about to be recorded
        void BeginFrame(uint32_t slot);
        /// The frame is closed without a submit
        void AbandonFrame();
        /// A pass the caller left open is ended (and said so), before the frame is
        void ClosePassAtPresent();

        /// Calls @p record while the recording calls go into the 2D pass the backend has open in @p cmd, over a target of @p extent: the way in of
        /// the 2D path (GpuPainter2D). It is no pass of the device, so IsRecordingPass() stays false, and its draws are not counted: the renderer
        /// counted the batch. @p newPass: it is not the pass of the call before, or something else recorded into it since; then nothing counts as
        /// bound, and the viewport and the scissor become the whole target
        void RecordInto2DPass(PassKey<VulkanRendererBackend>, VkCommandBuffer cmd, VkExtent2D extent, bool newPass, FunctionRef<void()> record);

        /// True between a BeginPass() and its EndPass() that record
        [[nodiscard]] bool IsRecordingPass() const {
            return _pass == VulkanGpuPassState::Recording;
        }
        [[nodiscard]] VulkanGpuResources& GetResources() {
            return _resources;
        }
        /// The bytes of the memory behind SetFrameGeometry(), AddFrameInstances() and AddFrameStorage(), over every frame slot
        [[nodiscard]] uint64_t GetFrameGeometryCapacity() const {
            return _frameGeometry.GetCapacity();
        }

        IntrusivePtr<IGpuBuffer> CreateBuffer(const BufferDesc& desc, Span<const std::byte> initial) override {
            return _resources.CreateBuffer(desc, initial);
        }
        std::expected<IntrusivePtr<IGpuPipeline>, String> CreatePipeline(const PipelineDesc& desc) override {
            return _resources.CreatePipeline(desc);
        }
        IntrusivePtr<IGpuDepthTexture> CreateDepthTexture(uint32_t width, uint32_t height) override {
            return _resources.CreateDepthTexture(width, height);
        }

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
        /// Where a block of AddFrameInstances() lies in the memory of the frame slot
        struct InstanceBlock {
            GpuFrameInstances handle;  ///< as it was given out
            VkBuffer buffer = VK_NULL_HANDLE;
            VkDeviceSize offset = 0;
        };

        /// Where a block of AddFrameStorage() lies in the memory of the frame slot
        struct StorageBlock {
            GpuFrameStorage handle;  ///< as it was given out
            VkBuffer buffer = VK_NULL_HANDLE;
            VkDeviceSize offset = 0;
            VkDeviceSize size = 0;
        };

        /// What is bound in the open pass
        struct Bound {
            // Held, so that a release in the middle of a pass leaves no dangling pointer
            IntrusivePtr<VulkanGpuPipeline> pipeline;
            // A slot holds one of the three at most. A target is a VulkanRenderTarget of this device: SetTargetTexture() checked it
            Array<IntrusivePtr<VulkanTexture>, kMaxTextureSlots> textures;
            Array<IntrusivePtr<VulkanGpuDepthTexture>, kMaxTextureSlots> depthTextures;
            Array<IntrusivePtr<IRenderTarget>, kMaxTextureSlots> targetTextures;
            Array<TextureSampling, kMaxTextureSlots> samplings{};  ///< of the slots that hold one of textures, its level within the device's
            uint32_t staleTextures = 0;                            ///< a bit per slot whose set the next draw has to bind
            bool hasVertexBuffer = false;
            uint32_t indexCapacity = 0;   ///< indices the bound index buffer holds; 0 without one
            GpuFrameInstances instances;  ///< empty without one
            uint32_t firstInstance = 0;
            Array<bool, kConstantsSlotCount> constantsSet{};
            VulkanGpuUniformRing::Block frameConstants;  ///< the last Frame block, valid while constantsSet says so
            GpuFrameStorage storage;                     ///< empty without one
            bool staleFrameSet = false;                  ///< the next draw has to bind set 0
        };

        /// True when a recording call may record: false in a skipped frame, and (reported) outside a pass
        [[nodiscard]] bool RequirePass(StringView call);
        void Report(VulkanGpuFault fault, StringView reason);
        /// False (reported) when a constant block or a texture the pipeline reads is not set
        [[nodiscard]] bool HasAllInputs();
        /// The set of the texture bound to @p slot, which one of the three kinds it is
        [[nodiscard]] VkDescriptorSet GetSlotSet(uint32_t slot) const;
        /// Binds set 0 as the bound pipeline reads it: the Frame block, the storage block, the screen texture. False when no set can be had
        [[nodiscard]] bool BindFrameSet();
        void SetWholeTarget();
        void ApplyViewport(const Rect& rect);

        // Null before Initialize() and after Destroy()
        VulkanRendererBackend* _backend = nullptr;
        VulkanGpuResources _resources;
        VulkanGpuUniformRing _frameConstants;
        Array<VulkanGpuFrameSets, kVulkanSetZeroKinds> _frameSets;  // by what the set holds; those of no or the Frame block alone stay empty
        // Holds the instance and storage blocks too
        VulkanGeometryBuffer _frameGeometry;
        Vector<InstanceBlock> _instanceBlocks;  // of the frame being recorded
        Vector<StorageBlock> _storageBlocks;    // the same
        VkDeviceSize _storageAlignment = 1;     // of the offset of a storage buffer descriptor
        uint32_t _maxAnisotropy = 1;
        uint64_t _frame = 0;  // counts BeginFrame(), which dates a block
        VkDevice _vkDevice = VK_NULL_HANDLE;
        uint32_t _frameSlot = 0;
        uint32_t _reportedFaults = 0;  ///< a bit per VulkanGpuFault

        VulkanGpuPassState _pass = VulkanGpuPassState::Closed;
        VkCommandBuffer _cmd = VK_NULL_HANDLE;
        VkExtent2D _extent = {};
        bool _passHasColor = false;
        // The format of the colour attachment of the open pass: Output for the back buffer and for the 2D path
        ColorFormat _passColorFormat = ColorFormat::Output;
        // The render target the open pass draws into, null for the back buffer. Compared with, never read through
        const IRenderTarget* _passTarget = nullptr;
        // The depth attachment of the open pass, null without one. Compared with, never read through
        const IGpuDepthTexture* _passDepth = nullptr;
        // The viewport covers no pixel of the target, so the draws show nothing
        bool _viewportEmpty = false;
        Bound _bound;
    };

}  // namespace BECore
