#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Utils/PassKey.h>
#include <CoreVulkan/Gpu/VulkanGpuDevice.h>
#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanFramePolicy.h>
#include <CoreVulkan/VulkanGeometryBuffer.h>
#include <CoreVulkan/VulkanGeometryPipeline.h>
#include <CoreVulkan/VulkanGpuTimer.h>
#include <CoreVulkan/VulkanOffscreenOutput.h>
#include <CoreVulkan/VulkanReadback.h>
#include <CoreVulkan/VulkanRectPipeline.h>
#include <CoreVulkan/VulkanRenderTarget.h>
#include <CoreVulkan/VulkanSwapchain.h>
#include <CoreVulkan/VulkanTexturePipeline.h>
#include <EASTL/vector.h>
#include <expected>
#include <vulkan/vulkan.h>

struct SDL_Window;

namespace BECore {

    namespace SDLEvents {
        struct WindowEvent;
    }

    /**
     * Vulkan renderer backend implementing IRenderer.
     *
     * Frame lifecycle:
     *   NewFrameEvent      -> AcquireFrame(): follow the window (rebuild the swapchain when its pixel size changed),
     *                         acquire the image, open the command buffer; a minimized window skips the frame
     *   Application        -> BeginFrame(color): keep the frame colour (the pass is not opened yet)
     *   [widget Draw()]    -> widgets record commands; the swapchain render pass opens at the first draw, batch submit or ImGui
     *                         render into the back buffer (an offscreen pass may come first: SetRenderTarget() needs no open pass)
     *   RenderPresentEvent -> Present(): open the pass when nothing did (an empty frame still clears) or when the back buffer is not left
     *                         ready to present, end the pass and the command buffer, submit, present
     * A skipped frame records nothing: every draw, SetRenderTarget and the ImGui render check that a frame is open.
     *
     * The passes of GetGpuDevice() are recorded into the same command buffer. One ends the open 2D pass: what comes after it opens the
     * back-buffer pass again in a form that loads the image, and the pass of a bound render target is resumed the same way when the pass of
     * the device ends.
     *
     * Without a window (InitializeOffscreen()) no event drives it: BeginFrame() opens the frame, the back buffer (the "swapchain pass" in the
     * names) is a VulkanOffscreenOutput and Present() only submits. There is no ImGui.
     */
    class VulkanRendererBackend : public IRenderer {
        BE_CLASS(VulkanRendererBackend)

    public:
        static constexpr int kMaxFramesInFlight = 2;

        VulkanRendererBackend() = default;
        ~VulkanRendererBackend() override = default;

        bool Initialize(IMainWindow& window) override;
        /// Starts the backend without a window, with a back buffer of `width` x `height` pixels on the device `adapter` of
        /// VulkanDevice::ListGraphicsDevices(). Call Destroy() after a failure too.
        [[nodiscard]] std::expected<void, VulkanDeviceError> InitializeOffscreen(uint32_t width, uint32_t height, uint32_t adapter);
        void SetUncapped(bool uncapped) override {
            _swapchain.SetUncapped(uncapped);
        }
        void Destroy() override;
        void WaitIdle() override;
        void BeginFrame(const Color& clearColor) override;
        void EndFrame() override;
        void Clear(const Color& color) override;
        void Present() override;
        /// The next frame that is submitted copies its image, and its Present() waits for the GPU and calls back before it presents. Calls
        /// back at once with an error when the image cannot be copied (not started, or a surface that does not allow it)
        void RequestCapture(CaptureCallback callback) override;
        void DrawFilledRect(float x, float y, float w, float h, const Color& color) override;
        using IRenderer::DrawTexture;
        void DrawTexture(ITexture& texture, const Rect* srcRect, float dstX, float dstY, float dstW, float dstH, const Color& tint) override;
        void DrawGeometry(ITexture* texture, Span<const GeometryVertex> vertices, Span<const int> indices, float translateX, float translateY) override;
        /// Made on the first call after a start, so a 2D game makes nothing for it. Null before a start and when the back buffer is not sRGB
        [[nodiscard]] IGpuDevice* GetGpuDevice() override;
        [[nodiscard]] String GetNoGpuDeviceReason() const override;
        using IRenderer::CreateTexture;
        IntrusivePtr<ITexture> CreateTexture(const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips) override;

        IntrusivePtr<IRenderTarget> CreateRenderTarget(uint32_t width, uint32_t height) override;
        void SetRenderTarget(IRenderTarget* target) override;
        void UnsetRenderTarget() override;

        float GetOutputWidth() const override {
            return static_cast<float>(_currentExtent.width);
        }
        float GetOutputHeight() const override {
            return static_cast<float>(_currentExtent.height);
        }

        // Vulkan handles exposed for imgui_impl_vulkan integration
        VkInstance GetVkInstance() const {
            return _device.GetInstance();
        }
        VkPhysicalDevice GetVkPhysicalDevice() const {
            return _device.GetPhysicalDevice();
        }
        VkDevice GetVkDevice() const {
            return _device.GetDevice();
        }
        VkQueue GetVkGraphicsQueue() const {
            return _device.GetGraphicsQueue();
        }
        VkRenderPass GetVkRenderPass() const {
            return GetBackBufferRenderPass();
        }
        uint32_t GetGraphicsQueueFamily() const {
            return _device.GetQueueFamilies().graphicsFamily;
        }
        uint32_t GetCurrentImageIndex() const {
            return _currentImageIndex;
        }
        VkCommandBuffer GetCurrentCommandBuffer() const;
        uint32_t GetMinImageCount() const {
            return kMaxFramesInFlight;
        }

        VkCommandPool GetCommandPool() const {
            return _commandPool;
        }
        VulkanTexturePipeline& GetTexturePipeline() {
            return _texturePipeline;
        }
        const VulkanDevice& GetVulkanDevice() const {
            return _device;
        }

        // What VulkanGpuDevice asks of the frame, in this order for a pass

        /// False between frames and in a skipped one
        [[nodiscard]] bool IsFrameOpen(PassKey<VulkanGpuDevice>) const {
            return _frameAcquired;
        }
        /// Where the pass of @p desc draws, or why the backend cannot draw it. Changes nothing
        [[nodiscard]] std::expected<VulkanGpuTarget, StringView> FindGpuTarget(PassKey<VulkanGpuDevice>, const PassDesc& desc) const;
        /// The pass into @p target is about to begin: ends the open 2D pass, and orders the first pass of the frame on the back buffer after
        /// what used the image before
        void BeginGpuTarget(PassKey<VulkanGpuDevice>, const VulkanGpuTarget& target);
        /// The pass has ended: resumes the 2D pass of the bound render target
        void EndGpuTarget(PassKey<VulkanGpuDevice>);
        /// Tells what was written since the last abandoned frame from what was written before it (IsWritten())
        [[nodiscard]] uint32_t GetWriteEpoch(PassKey<VulkanGpuDevice>) const {
            return _writeEpoch;
        }
        void CountGpuDraw(PassKey<VulkanGpuDevice>, const ITexture* texture, uint64_t triangles) {
            CountDraw(texture, triangles);
        }

    protected:
        // One geometry draw of the quads gathered by the batcher (IRenderer), at the flush: under the scissor of the clip in effect then
        void SubmitBatch(const RenderBatch& batch) override;
        [[nodiscard]] bool CanDrawTexture(const ITexture& texture) const override;

    private:
        // The scissor of the next draw: the clip rect cut to the current extent, or the whole extent when nothing is
        // clipped. False when the clip leaves nothing visible, so the draw is skipped.
        bool ResolveScissor(VkRect2D& scissor) const;

        // The descriptor set of a draw that has no texture: one white texel, made on first use. Null when it cannot be made.
        VkDescriptorSet GetWhiteTextureDescriptorSet();

        // The back buffer: the current swapchain image, or the offscreen output
        VkRenderPass GetBackBufferRenderPass() const;
        VkFramebuffer GetBackBufferFramebuffer() const;
        VkImageView GetBackBufferImageView() const;
        // The layout a frame leaves the back buffer in
        VkImageLayout GetBackBufferFinalLayout() const;
        VkExtent2D GetBackBufferExtent() const;
        VkFormat GetBackBufferFormat() const;

        // What both ways of starting need once the device and the back buffer exist
        bool InitializeFrameResources();

        bool CreateCommandPool();
        bool CreateCommandBuffers();
        bool CreateSyncObjects();
        /// Makes one render-finished semaphore per image of the current swapchain; the old ones go only after the new ones exist
        bool RemakeRenderFinishedSemaphores();
        // A fresh signaled fence and, with a window, image-available semaphore for one frame slot (see AbandonFrame())
        bool RemakeSlotSyncObjects(uint32_t frameIdx);

        // False when `result` of a call the frame makes itself (`what`, for the log) means the frame must not go on.
        // A failure is logged once per cause and streak; a lost device is terminal (_deviceLost).
        bool FrameCallSucceeded(VkResult result, StringView what);

        // The frame failed after an image was acquired or while it was recorded: closes the frame without a submit
        // (the slot does not advance), marks the swapchain dirty and makes the slot's sync objects again
        void AbandonFrame(uint32_t frameIdx);

        // Waits for the frame slot, acquires the next swapchain image (with a window) and opens the command buffer.
        // Called from OnNewFrame(), or from BeginFrame() without a window — BEFORE the swapchain render pass begins so that
        // ViewportWidget can insert an offscreen render pass first.
        void AcquireFrame();

        // Rebuilds the swapchain when the window's pixel size (returned in the arguments) is not the one it was made for.
        // False when the frame is to be skipped: a minimized window (it sleeps a little, so that the loop does not spin)
        // or a failed rebuild.
        bool FollowWindow(int& pixelWidth, int& pixelHeight);

        // Acquires into _currentImageIndex, rebuilding an out-of-date swapchain once. False when the frame is to be skipped.
        bool AcquireSwapchainImage(uint32_t frameIdx, int pixelWidth, int pixelHeight);

        // How a capture of the back buffer is read back, or why there can be none
        [[nodiscard]] std::expected<VulkanSwapchainPolicy::CaptureOrder, StringView> FindCaptureOrder() const;
        // Records the copy of the back buffer into _readback, after its last pass
        [[nodiscard]] std::expected<VulkanSwapchainPolicy::CaptureOrder, StringView> RecordCapture(VkCommandBuffer cmd);
        // When the frame just submitted answers the capture request: waits for the submit of its slot, which holds the copy, and calls back
        void ServeCapture(uint32_t frameIdx);

        // Waits for the GPU and rebuilds the swapchain for the pixel size. True when the new swapchain is in place;
        // false for a size of zero (minimized) or a failure, and then the swapchain is still marked dirty.
        bool RecreateSwapchain(int pixelWidth, int pixelHeight);

        // The one place that reads the status of an acquire or a present: marks the swapchain dirty when it must be
        // rebuilt, logs a failure, and returns what the frame does next (VulkanSwapchainPolicy::ActionAfter)
        VulkanSwapchainPolicy::SwapchainAction HandleSwapchainStatus(SwapchainStatus status, VulkanSwapchainPolicy::SwapchainStage stage);

        // true when a draw into the current pass can be recorded: opens the swapchain pass when the frame is acquired and no pass is open
        // (an offscreen pass counts as open). False in a skipped frame and inside a pass of the GPU device.
        bool EnsureDrawPass();
        // Begins the swapchain render pass, when the frame is acquired: it clears the image to the colour of BeginFrame(), or loads it when a
        // pass of this frame wrote it
        void OpenSwapchainPass();
        void EndSwapchainPass();
        // Begins @p renderPass, one of the bound render target's family, on that target
        void BeginTargetPass(VkRenderPass renderPass, const VkClearColorValue& clearColor);
        void EndTargetPass();
        [[nodiscard]] bool IsGpuPassOpen() const {
            return _gpuDevice && _gpuDevice->IsRecordingPass();
        }
        // An engine colour (sRGB) in the colour space of the attachment
        VkClearColorValue ToClearValue(const Color& color) const;

        void OnNewFrame();
        void OnRenderPresent();
        void OnWindowEvent(const SDLEvents::WindowEvent& event);

        void OnImGuiInit();
        void OnImGuiShutdown();
        void OnImGuiNewFrame();
        void OnImGuiRender();

        // Writes the vertices (translation, then view transform, on the CPU; the opacity when @p fade) and the indices into the frame slot's
        // geometry buffer and records one indexed draw under the scissor of the clip stack. The indices are valid. Returns the triangles drawn,
        // 0 when the clip leaves nothing or the memory cannot be had.
        size_t RecordGeometry(VkDescriptorSet descriptorSet, Span<const GeometryVertex> vertices, Span<const int> indices, float translateX, float translateY, const ViewTransform& view, bool fade);

        // Draws take only straight alpha: logs once, the first time a draw comes with another blend mode, then draws as usual
        void WarnIfBlendModeIgnored(BlendMode mode);

        VulkanDevice _device;
        VulkanSwapchain _swapchain;
        // The back buffer without a window, instead of the swapchain
        VulkanOffscreenOutput _offscreenOutput;
        // The copy of the back buffer for a capture
        VulkanReadback _readback;
        VulkanRectPipeline _rectPipeline;
        VulkanTexturePipeline _texturePipeline;
        VulkanGeometryPipeline _geometryPipeline;
        // Vertices and indices of DrawGeometry(), a set per frame in flight (rewound in AcquireFrame())
        VulkanGeometryBuffer _geometryBuffer;
        // Freed in Destroy(), while the descriptor pool of the texture pipeline is still there
        IntrusivePtr<ITexture> _whiteTexture;
        // FrameStats::gpuMs: a pair of timestamps per frame slot, read in AcquireFrame()
        VulkanGpuTimer _gpuTimer;

        // Null until GetGpuDevice() is asked after a start
        IntrusivePtr<VulkanGpuDevice> _gpuDevice;
        // The shared objects of the device could not be made: not tried again until the next start
        bool _gpuDeviceFailed = false;
        // Between a successful start and Destroy()
        bool _started = false;

        VkSurfaceKHR _surface = VK_NULL_HANDLE;

        // The surface format the floating ImGui windows ask for (ImGuiViewportFormat); the backend reads it through
        // a pointer when it makes such a window, so it has to live as long as ImGui does
        VkFormat _imguiViewportFormat = VK_FORMAT_UNDEFINED;

        // The window the surface belongs to (owned by SDLMainWindow, not destroyed here); its pixel size is read every frame
        SDL_Window* _window = nullptr;
        // The pixel size the swapchain was last created for: what the window is compared with, not the extent the
        // surface gave back (they may differ, and the swapchain must not be rebuilt on every frame because of it)
        VkExtent2D _requestedPixelExtent = {};
        // The swapchain must be rebuilt before the next frame (a window event, a suboptimal or out-of-date result)
        bool _swapchainDirty = false;
        // Started by InitializeOffscreen(): no window, surface, swapchain or semaphores
        bool _offscreen = false;
        // The capture request not yet served
        CaptureCallback _captureCallback;
        // Set when the submitted frame that Present() is about to finish answers the request: with how to read its copy, or why it has none
        Optional<std::expected<VulkanSwapchainPolicy::CaptureOrder, StringView>> _captureOutcome;
        bool _blendWarned = false;

        VkCommandPool _commandPool = VK_NULL_HANDLE;
        Vector<VkCommandBuffer> _commandBuffers;

        // Per in-flight frame
        Vector<VkSemaphore> _imageAvailableSemaphores;
        Vector<VkFence> _inFlightFences;
        // Per swapchain image, indexed by _currentImageIndex: the presentation engine holds the wait semaphore of a
        // present until the image is acquired again, so a semaphore per frame slot may be signaled while still pending
        Vector<VkSemaphore> _renderFinishedSemaphores;

        uint32_t _currentFrame = 0;
        uint32_t _currentImageIndex = 0;

        // true when the command buffer is open (frame acquired, not yet presented)
        bool _frameAcquired = false;
        // true when the command buffer of the frame was submitted and the image waits to be presented
        bool _frameSubmitted = false;
        // true when inside the swapchain render pass
        bool _inSwapchainPass = false;
        // The layout the passes of this frame left the back buffer in; undefined while none has written it
        VkImageLayout _backBufferLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        // A 2D draw came inside a pass of the GPU device and was said so
        bool _loggedDrawInGpuPass = false;
        // The device is lost, or the sync objects of a slot could not be made again: AcquireFrame() skips every frame
        // (sleeping, so the loop does not spin) and only Destroy() is left to do
        bool _deviceLost = false;
        // The VkResult that was logged last in the going failure streak, VK_SUCCESS when there is none
        VkResult _lastLoggedFailure = VK_SUCCESS;
        // The render target between SetRenderTarget() and UnsetRenderTarget()
        IntrusivePtr<VulkanRenderTarget> _boundTarget;
        // true when inside the 2D pass of _boundTarget; a pass of the GPU device suspends it
        bool _inOffscreenPass = false;
        // The open pass of the GPU device draws into the back buffer
        bool _gpuPassOnBackBuffer = false;
        // A new one begins when a frame is abandoned: what it wrote into an image is not there
        uint32_t _writeEpoch = 1;
        // Present() found an offscreen pass open and said so: the caller's mistake repeats every frame, the log line must not
        bool _loggedOpenPassAtPresent = false;

        // Current render extent — offscreen target size or swapchain extent depending on active pass
        VkExtent2D _currentExtent = {};

        // The colour of Clear() for the offscreen pass that opens next, in the colour space of the attachment (_linearColors)
        VulkanFramePolicy::ClearColorSlot _clearColor;
        // The colour BeginFrame() named for the swapchain pass; opaque black until the first BeginFrame()
        VkClearColorValue _frameClearColor{{0.0f, 0.0f, 0.0f, 1.0f}};
        bool _linearColors = false;  // the back buffer is sRGB: every colour of the engine (an sRGB value) is made linear before it is written
    };

}  // namespace BECore
