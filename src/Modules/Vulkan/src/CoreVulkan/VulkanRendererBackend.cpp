#include "VulkanRendererBackend.h"

#include <imgui_vert_spv.h>

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/Memory/MemTag.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Renderer/ITexture.h>
#include <CoreSDL/SDLEvents.h>
#include <CoreSDL/SDLMainWindow.h>
#include <CoreVulkan/VulkanFramePolicy.h>
#include <CoreVulkan/VulkanRenderTarget.h>
#include <CoreVulkan/VulkanScissor.h>
#include <CoreVulkan/VulkanTexture.h>
#include <CoreVulkan/VulkanTextureUpload.h>
#include <Events/ApplicationEvents.h>
#include <Events/RenderEvents.h>
#include <Generated/VulkanRendererBackend.gen.hpp>
#include <SDL3/SDL_vulkan.h>
#include <backends/imgui_impl_sdl3.h>
#include <backends/imgui_impl_vulkan.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr size_t kIndicesPerTriangle = 3;

        bool MakeSemaphore(VkDevice device, VkSemaphore& semaphore) {
            VkSemaphoreCreateInfo semInfo{};
            semInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
            return vkCreateSemaphore(device, &semInfo, nullptr, &semaphore) == VK_SUCCESS;
        }

        // Signaled, so that the first wait on the slot does not wait for a submit that never happened
        bool MakeSignaledFence(VkDevice device, VkFence& fence) {
            VkFenceCreateInfo fenceInfo{};
            fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
            fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
            return vkCreateFence(device, &fenceInfo, nullptr, &fence) == VK_SUCCESS;
        }

        // A minimized window skips its frames; this sleep keeps the loop from spinning at full speed meanwhile
        constexpr uint32_t kMinimizedSleepMs = 16;
        // The same after a swapchain that could not be rebuilt, so that a lasting failure does not log 60 times a second
        constexpr uint32_t kRecreateFailedSleepMs = 100;

        using namespace VulkanSwapchainPolicy;

    }  // namespace

    bool VulkanRendererBackend::Initialize(IMainWindow& window) {
        BE_PROFILE_SCOPE("Vulkan::Initialize");
        auto* sdlWindow = dynamic_cast<SDLMainWindow*>(&window);
        if (!sdlWindow) {
            LOG_ERROR("VulkanRendererBackend: IMainWindow is not a SDLMainWindow");
            return false;
        }

        SDL_Window* nativeWindow = sdlWindow->GetSDLWindow();
        if (!nativeWindow) {
            LOG_ERROR("VulkanRendererBackend: SDL_Window is null");
            return false;
        }

        const SDL_WindowFlags windowFlags = SDL_GetWindowFlags(nativeWindow);
        if (!(windowFlags & SDL_WINDOW_VULKAN)) {
            LOG_ERROR("VulkanRendererBackend: SDL_Window was not created with SDL_WINDOW_VULKAN flag. "
                      "Add windowFlags=\"SDL_WINDOW_VULKAN\" to SDLWindowConfig.xml");
            return false;
        }

        // The instance comes first for the surface, and the surface for the queue pick of the device
        if (!_device.InitializeInstance(nativeWindow)) {
            return false;
        }

        if (!SDL_Vulkan_CreateSurface(nativeWindow, _device.GetInstance(), nullptr, &_surface)) {
            LOG_ERROR("VulkanRendererBackend: SDL_Vulkan_CreateSurface failed");
            return false;
        }

        if (!_device.InitializeDevice(_surface)) {
            return false;
        }

        _window = nativeWindow;

        // The swapchain has the pixel size of the surface (more than the window's size in units on a high-density
        // display); a window that starts minimized has none yet, so the configured size stands in until the first rebuild
        int width = 0;
        int height = 0;
        SDL_GetWindowSizeInPixels(_window, &width, &height);
        if (IsMinimized(width, height)) {
            const float density = window.GetPixelDensity();
            width = static_cast<int>(std::lround(static_cast<float>(window.GetWidth()) * density));
            height = static_cast<int>(std::lround(static_cast<float>(window.GetHeight()) * density));
        }
        _requestedPixelExtent = {static_cast<uint32_t>(std::max(width, 0)), static_cast<uint32_t>(std::max(height, 0))};

        if (!_swapchain.Initialize(_device, _surface, width, height) || !InitializeFrameResources()) {
            return false;
        }

        Subscribe<RenderEvents::NewFrameEvent, &VulkanRendererBackend::OnNewFrame>(this);
        Subscribe<RenderEvents::RenderPresentEvent, &VulkanRendererBackend::OnRenderPresent>(this);
        Subscribe<SDLEvents::WindowEvent, &VulkanRendererBackend::OnWindowEvent>(this);
        Subscribe<RenderEvents::ImGuiInitEvent, &VulkanRendererBackend::OnImGuiInit>(this);
        Subscribe<RenderEvents::ImGuiShutdownEvent, &VulkanRendererBackend::OnImGuiShutdown>(this);
        Subscribe<RenderEvents::ImGuiNewFrameEvent, &VulkanRendererBackend::OnImGuiNewFrame>(this);
        Subscribe<RenderEvents::ImGuiRenderEvent, &VulkanRendererBackend::OnImGuiRender>(this);
        Subscribe<ApplicationEvents::ApplicationCleanUpEvent, &VulkanRendererBackend::Destroy>(this);

        LOG_INFO("VulkanRendererBackend: Initialized successfully");
        return true;
    }

    std::expected<void, VulkanDeviceError> VulkanRendererBackend::InitializeOffscreen(uint32_t width, uint32_t height, uint32_t adapter) {
        BE_PROFILE_SCOPE("Vulkan::InitializeOffscreen");
        if (const std::expected<void, VulkanDeviceError> instance = _device.InitializeHeadlessInstance(); !instance) {
            return instance;
        }
        const std::expected<Vector<VkPhysicalDevice>, VulkanDeviceError> adapters = _device.ListGraphicsDevices();
        if (!adapters) {
            return std::unexpected(adapters.error());
        }
        if (adapter >= adapters->size()) {
            LOG_ERROR("VulkanRendererBackend: there is no adapter {}, only {}", adapter, adapters->size());
            return std::unexpected(VulkanDeviceError::Failed);
        }
        if (const std::expected<void, VulkanDeviceError> device = _device.InitializeHeadlessDevice((*adapters)[adapter]); !device) {
            return device;
        }

        _offscreen = true;
        if (!_offscreenOutput.Initialize(_device, width, height) || !InitializeFrameResources()) {
            return std::unexpected(VulkanDeviceError::Failed);
        }
        LOG_INFO("VulkanRendererBackend: Initialized offscreen, {} x {}", width, height);
        return {};
    }

    bool VulkanRendererBackend::InitializeFrameResources() {
        // The render pass is kept for the life of the backend (a recreated swapchain keeps the format), so the colour space is decided once
        _linearColors = IsSrgbFormat(GetBackBufferFormat());

        if (!_rectPipeline.Initialize(_device.GetDevice(), GetBackBufferRenderPass(), _linearColors)) {
            return false;
        }

        if (!_texturePipeline.Initialize(_device.GetDevice(), GetBackBufferRenderPass(), _linearColors)) {
            return false;
        }

        if (!_geometryPipeline.Initialize(_device.GetDevice(), GetBackBufferRenderPass(), _linearColors, _texturePipeline.GetDescriptorSetLayout())) {
            return false;
        }

        if (!_geometryBuffer.Initialize(_device, kMaxFramesInFlight)) {
            return false;
        }

        if (!CreateCommandPool()) {
            return false;
        }
        if (!CreateCommandBuffers()) {
            return false;
        }
        if (!CreateSyncObjects()) {
            return false;
        }
        _gpuTimer.Initialize(_device, kMaxFramesInFlight);

        // The geometry pipeline draws a batch in one call; the clip is the scissor of that call (SubmitBatch)
        SetBatchingEnabled(true);
        _started = true;
        return true;
    }

    IGpuDevice* VulkanRendererBackend::GetGpuDevice() {
        // The shaders write linear colours, which only an sRGB attachment encodes
        if (!_gpuDevice && _started && _linearColors && !_gpuDeviceFailed) {
            IntrusivePtr<VulkanGpuDevice> device = New<VulkanGpuDevice>();
            const VulkanGpuResources::Setup setup{&_device, _commandPool, GetBackBufferFormat(), _texturePipeline.GetDescriptorSetLayout(), kMaxFramesInFlight, _currentFrame};
            if (device->Initialize(*this, setup)) {
                _gpuDevice = std::move(device);
            } else {
                _gpuDeviceFailed = true;
            }
        }
        return _gpuDevice.Get();
    }

    String VulkanRendererBackend::GetNoGpuDeviceReason() const {
        if (!_started) {
            return String("the Vulkan backend is not started");
        }
        if (!_linearColors) {
            return String("the back buffer of the Vulkan backend is not sRGB");
        }
        return String("the shared GPU objects of the Vulkan backend could not be made");
    }

    VkRenderPass VulkanRendererBackend::GetBackBufferRenderPass() const {
        return _offscreen ? _offscreenOutput.GetRenderPass() : _swapchain.GetRenderPass();
    }

    VkFramebuffer VulkanRendererBackend::GetBackBufferFramebuffer() const {
        return _offscreen ? _offscreenOutput.GetFramebuffer() : _swapchain.GetFramebuffer(_currentImageIndex);
    }

    VkImageView VulkanRendererBackend::GetBackBufferImageView() const {
        return _offscreen ? _offscreenOutput.GetImageView() : _swapchain.GetImageView(_currentImageIndex);
    }

    VkImageLayout VulkanRendererBackend::GetBackBufferFinalLayout() const {
        // Offscreen the image stays an attachment, for the readback
        return _offscreen ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    }

    VkExtent2D VulkanRendererBackend::GetBackBufferExtent() const {
        return _offscreen ? _offscreenOutput.GetExtent() : _swapchain.GetExtent();
    }

    VkFormat VulkanRendererBackend::GetBackBufferFormat() const {
        return _offscreen ? VulkanOffscreenOutput::kFormat : _swapchain.GetImageFormat();
    }

    void VulkanRendererBackend::WaitIdle() {
        BE_PROFILE_SCOPE("Vulkan::WaitIdle");
        Flush();  // the caller wants everything it drew to have been submitted
        if (_device.GetDevice() != VK_NULL_HANDLE) {
            vkDeviceWaitIdle(_device.GetDevice());
        }
    }

    void VulkanRendererBackend::Destroy() {
        VkDevice vkDevice = _device.GetDevice();
        if (vkDevice != VK_NULL_HANDLE) {
            vkDeviceWaitIdle(vkDevice);

            // The pass is gone, so the open batch is not submitted; dropping it releases its texture while the descriptor pool is still there
            DiscardBatch();
            // While the device is there: this may be the last reference
            _boundTarget = {};

            // A start that failed may have made only some of these
            for (const VkSemaphore semaphore : _imageAvailableSemaphores) {
                vkDestroySemaphore(vkDevice, semaphore, nullptr);
            }
            for (const VkFence fence : _inFlightFences) {
                vkDestroyFence(vkDevice, fence, nullptr);
            }
            for (const VkSemaphore semaphore : _renderFinishedSemaphores) {
                vkDestroySemaphore(vkDevice, semaphore, nullptr);
            }
            _imageAvailableSemaphores.clear();
            _renderFinishedSemaphores.clear();
            _inFlightFences.clear();

            if (_commandPool != VK_NULL_HANDLE) {
                vkDestroyCommandPool(vkDevice, _commandPool, nullptr);
                _commandPool = VK_NULL_HANDLE;
            }
            _commandBuffers.clear();

            _gpuTimer.Destroy(vkDevice);

            // Before the texture pipeline, whose set layout its pipelines were made with. A caller may still hold the device: it is inert now
            if (_gpuDevice) {
                _gpuDevice->Destroy();
                _gpuDevice = {};
            }

            // The white texel's descriptor set belongs to the texture pipeline's pool, so it goes first
            _whiteTexture = {};
            _geometryBuffer.Destroy(vkDevice);
            _readback.Destroy(vkDevice);
            _rectPipeline.Destroy(vkDevice);
            _texturePipeline.Destroy(vkDevice);
            _geometryPipeline.Destroy(vkDevice);
            // A device without a window has no swapchain extension, so not even a null swapchain may be destroyed on it
            if (_offscreen) {
                _offscreenOutput.Destroy(vkDevice);
            } else {
                _swapchain.Destroy(_device);
            }
        }

        if (_surface != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(_device.GetInstance(), _surface, nullptr);
            _surface = VK_NULL_HANDLE;
        }

        _device.Destroy();

        // Nothing is left to record into
        _started = false;
        _gpuDeviceFailed = false;
        _offscreen = false;
        _frameAcquired = false;
        _frameSubmitted = false;
        _inSwapchainPass = false;
        _inOffscreenPass = false;
        _captureOutcome.reset();
        _currentFrame = 0;
        _currentExtent = {};

        // Last: the callback may call the renderer
        if (CaptureCallback pending = std::move(_captureCallback)) {
            pending(std::unexpected(String("the renderer was destroyed before the capture was taken")));
        }
    }

    bool VulkanRendererBackend::RecreateSwapchain(int pixelWidth, int pixelHeight) {
        BE_PROFILE_SCOPE("Vulkan::RecreateSwapchain");
        // The old framebuffers and image views may still be in use by the frames in flight
        vkDeviceWaitIdle(_device.GetDevice());
        // The framebuffers of GPU passes name the views that go; they are made again on demand
        if (_gpuDevice) {
            _gpuDevice->GetResources().GetFramebuffers().Clear();
        }

        switch (_swapchain.Recreate(_device, _surface, pixelWidth, pixelHeight)) {
            case SwapchainRecreateResult::Done:
                // The image count may have changed; the semaphores that a failed present left signaled go with the old ones
                if (!RemakeRenderFinishedSemaphores()) {
                    LOG_ERROR("VulkanRendererBackend: the render-finished semaphores could not be made again, the frame is skipped");
                    SDL_Delay(kRecreateFailedSleepMs);
                    break;
                }
                _requestedPixelExtent = {static_cast<uint32_t>(pixelWidth), static_cast<uint32_t>(pixelHeight)};
                _swapchainDirty = false;
                _currentExtent = _swapchain.GetExtent();
                return true;
            case SwapchainRecreateResult::ZeroExtent:
                SDL_Delay(kMinimizedSleepMs);
                break;
            default:
                // Recreate logged the cause. The swapchain stays dirty, so the next frame tries again
                SDL_Delay(kRecreateFailedSleepMs);
                break;
        }
        _swapchainDirty = true;
        return false;
    }

    SwapchainAction VulkanRendererBackend::HandleSwapchainStatus(SwapchainStatus status, SwapchainStage stage) {
        const SwapchainAction action = ActionAfter(stage, status);
        switch (action) {
            case SwapchainAction::Proceed:
                break;
            case SwapchainAction::ProceedAndRecreateLater:
            case SwapchainAction::RecreateAndRetry:
                _swapchainDirty = true;
                break;
            default:
                LOG_ERROR("VulkanRendererBackend: {}", stage == SwapchainStage::Acquire ? "acquiring a swapchain image failed, so the frame is skipped" : "presenting a swapchain image failed");
                break;
        }
        return action;
    }

    bool VulkanRendererBackend::FollowWindow(int& pixelWidth, int& pixelHeight) {
        // SDL_GetWindowSizeInPixels is the size of the surface, whatever the driver reports
        SDL_GetWindowSizeInPixels(_window, &pixelWidth, &pixelHeight);
        if (IsMinimized(pixelWidth, pixelHeight)) {
            SDL_Delay(kMinimizedSleepMs);
            return false;
        }
        return !NeedsRecreate(_requestedPixelExtent, pixelWidth, pixelHeight, _swapchainDirty) || RecreateSwapchain(pixelWidth, pixelHeight);
    }

    bool VulkanRendererBackend::AcquireSwapchainImage(uint32_t frameIdx, int pixelWidth, int pixelHeight) {
        FrameStatsCollector& frameStats = CoreManager::GetFrameStats();
        const auto acquire = [&] {
            SwapchainStatus status = SwapchainStatus::Failed;
            {
                BE_PROFILE_SCOPE("Vulkan::AcquireImage");
                const FrameStatsCollector::StageScope waitStage(frameStats, FrameStage::Wait);
                status = _swapchain.AcquireNextImage(_device, _imageAvailableSemaphores[frameIdx], _currentImageIndex);
            }
            return HandleSwapchainStatus(status, SwapchainStage::Acquire);
        };
        SwapchainAction action = acquire();
        if (action == SwapchainAction::RecreateAndRetry) {
            // A failed acquire signaled nothing, so the semaphore is free for the second try. If that is out of date
            // too, the swapchain stays dirty and the next frame tries again.
            if (!RecreateSwapchain(pixelWidth, pixelHeight)) {
                return false;
            }
            action = acquire();
        }
        return action == SwapchainAction::Proceed || action == SwapchainAction::ProceedAndRecreateLater;
    }

    void VulkanRendererBackend::AcquireFrame() {
        BE_PROFILE_SCOPE("Vulkan::AcquireFrame");
        if (_frameAcquired) {
            return;
        }
        if (_deviceLost) {
            SDL_Delay(kMinimizedSleepMs);
            return;
        }

        int pixelWidth = 0;
        int pixelHeight = 0;
        if (!_offscreen && !FollowWindow(pixelWidth, pixelHeight)) {
            return;
        }

        VkDevice vkDevice = _device.GetDevice();
        const uint32_t frameIdx = _currentFrame;

        // Wait until the GPU finishes the previous use of this frame slot. The fence is reset only in EndFrame(),
        // right before the submit that signals it again, so a frame that fails before the submit leaves it signaled
        // and the next wait on the slot cannot hang.
        //
        // The fence wait and the acquire are where vsync and a busy GPU block the thread: they are the Wait stage
        // (a sibling of the others, inside cpuMs), not the work of the frame. Each scope covers the one call only, so
        // a swapchain rebuild in between and the handling of the result are not counted as waiting; the stage adds up
        // the scopes of a frame.
        FrameStatsCollector& frameStats = CoreManager::GetFrameStats();
        VkResult waited = VK_SUCCESS;
        {
            BE_PROFILE_SCOPE("Vulkan::WaitFence");
            const FrameStatsCollector::StageScope waitStage(frameStats, FrameStage::Wait);
            BE_MEM_TAG(Driver);
            waited = vkWaitForFences(vkDevice, 1, &_inFlightFences[frameIdx], VK_TRUE, VulkanFramePolicy::kFenceTimeoutNs);
        }
        if (!FrameCallSucceeded(waited, "waiting for the GPU")) {
            return;
        }
        // The slot's last submit has finished, so its timestamps can be read, whatever becomes of this frame
        if (const Optional<double> gpuMs = _gpuTimer.TakeResult(_device, frameIdx)) {
            frameStats.SetGpuTime(*gpuMs);
        }

        if (!_offscreen && !AcquireSwapchainImage(frameIdx, pixelWidth, pixelHeight)) {
            return;
        }

        BE_PROFILE_SCOPE("Vulkan::BeginCommands");

        // The fence of this slot was waited on above, so the GPU is done with the geometry of its last use
        _geometryBuffer.BeginFrame(frameIdx);
        if (_gpuDevice) {
            _gpuDevice->BeginFrame(frameIdx);
        }
        _backBufferLayout = VK_IMAGE_LAYOUT_UNDEFINED;

        VkCommandBuffer cmd = _commandBuffers[frameIdx];
        VkResult result = VK_SUCCESS;
        {
            BE_MEM_TAG(Driver);
            result = vkResetCommandBuffer(cmd, 0);
            if (result == VK_SUCCESS) {
                VkCommandBufferBeginInfo beginInfo{};
                beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
                result = vkBeginCommandBuffer(cmd, &beginInfo);
            }
        }
        if (!FrameCallSucceeded(result, "beginning the command buffer")) {
            AbandonFrame(frameIdx);
            return;
        }

        _gpuTimer.BeginFrame(cmd, frameIdx);

        _currentExtent = GetBackBufferExtent();  // what GetOutputWidth() answers before the first pass of the frame opens
        _frameAcquired = true;
    }

    void VulkanRendererBackend::BeginFrame(const Color& clearColor) {
        Flush();  // quads of the frame before never land in this one
        if (_offscreen) {
            AcquireFrame();  // no NewFrameEvent drives a backend without a window
        }
        _frameClearColor = ToClearValue(clearColor);
    }

    bool VulkanRendererBackend::EnsureDrawPass() {
        if (_inSwapchainPass || _inOffscreenPass) {
            return true;
        }
        if (!_frameAcquired) {
            return false;
        }
        if (IsGpuPassOpen()) {
            if (!_loggedDrawInGpuPass) {
                _loggedDrawInGpuPass = true;
                LOG_ERROR("VulkanRendererBackend: a 2D draw inside a pass of the GPU device is dropped (end the pass first)");
            }
            return false;
        }
        // A bound target whose pass could not be resumed: its draws do not go to the back buffer
        if (_boundTarget) {
            return false;
        }
        OpenSwapchainPass();
        return _inSwapchainPass;
    }

    void VulkanRendererBackend::OpenSwapchainPass() {
        if (!_frameAcquired || _inSwapchainPass) {
            return;
        }

        VkCommandBuffer cmd = _commandBuffers[_currentFrame];

        VkRenderPass renderPass = GetBackBufferRenderPass();
        if (_backBufferLayout != VK_IMAGE_LAYOUT_UNDEFINED) {
            // Only a pass of the GPU device leaves the image written between two of these, so it is there. The form that loads is compatible
            // with the one that clears: the pipelines and the framebuffer serve both
            VulkanGpuPassKey key;
            key.colorFormat = GetBackBufferFormat();
            key.colorLoadOp = PassLoadOp::Load;
            key.initialLayout = _backBufferLayout;
            key.finalLayout = GetBackBufferFinalLayout();
            renderPass = _gpuDevice->GetResources().GetRenderPasses().Get(key);
            if (renderPass == VK_NULL_HANDLE) {
                return;
            }
        } else if (_offscreen) {
            _offscreenOutput.RecordFrameBarrier(cmd);
        }

        VkClearValue clearValue{};
        clearValue.color = _frameClearColor;

        VkRenderPassBeginInfo rpBegin{};
        rpBegin.sType       = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpBegin.renderPass  = renderPass;
        rpBegin.framebuffer = GetBackBufferFramebuffer();
        rpBegin.renderArea  = {{0, 0}, GetBackBufferExtent()};
        rpBegin.clearValueCount = 1;
        rpBegin.pClearValues    = &clearValue;

        {
            BE_MEM_TAG(Driver);
            vkCmdBeginRenderPass(cmd, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);
        }

        _currentExtent   = GetBackBufferExtent();
        _inSwapchainPass = true;
    }

    void VulkanRendererBackend::EndSwapchainPass() {
        {
            BE_MEM_TAG(Driver);
            vkCmdEndRenderPass(_commandBuffers[_currentFrame]);
        }
        _inSwapchainPass = false;
        _backBufferLayout = GetBackBufferFinalLayout();
    }

    std::expected<VulkanGpuTarget, StringView> VulkanRendererBackend::FindGpuTarget(PassKey<VulkanGpuDevice>, const PassDesc& desc) const {
        VulkanGpuTarget target;
        target.commandBuffer = _commandBuffers[_currentFrame];
        if (!desc.colorAttachment) {
            return target;
        }

        VulkanRenderTarget* renderTarget = _boundTarget.Get();
        if (desc.target != nullptr) {
            renderTarget = dynamic_cast<VulkanRenderTarget*>(desc.target);
            if (renderTarget == nullptr || renderTarget->GetDevice() != _device.GetDevice()) {
                return std::unexpected(StringView("the target of the pass is no render target of this backend"));
            }
        }

        target.renderTarget = renderTarget;
        // The layout of the content a load would keep, undefined when there is none
        VkImageLayout content = VK_IMAGE_LAYOUT_UNDEFINED;
        if (renderTarget != nullptr) {
            target.colorView = renderTarget->GetImageView();
            target.extent = renderTarget->GetExtent();
            if (renderTarget->IsWritten(_writeEpoch)) {
                content = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            }
            target.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        } else {
            target.colorView = GetBackBufferImageView();
            target.extent = GetBackBufferExtent();
            // The open back-buffer pass ends before this one begins, so it counts as written
            content = _inSwapchainPass ? GetBackBufferFinalLayout() : _backBufferLayout;
            // The 2D pass that follows, at the latest in Present(), leaves the image in its final layout
            target.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }

        const bool loads = desc.colorLoadOp == PassLoadOp::Load;
        target.colorLoadOp = loads && content == VK_IMAGE_LAYOUT_UNDEFINED ? PassLoadOp::Clear : desc.colorLoadOp;
        target.initialLayout = target.colorLoadOp == PassLoadOp::Load ? content : VK_IMAGE_LAYOUT_UNDEFINED;
        // A load that finds nothing on the back buffer takes the colour the frame starts with; a render target has no such colour
        target.clearColor = loads && renderTarget == nullptr ? _frameClearColor : ToClearValue(desc.clearColor);
        return target;
    }

    void VulkanRendererBackend::BeginGpuTarget(PassKey<VulkanGpuDevice>, const VulkanGpuTarget& target) {
        if (_inSwapchainPass) {
            EndSwapchainPass();
        } else if (_inOffscreenPass) {
            EndTargetPass();
        }
        // A depth-only pass has no colour view: it writes neither the back buffer nor a target
        _gpuPassOnBackBuffer = target.colorView != VK_NULL_HANDLE && target.renderTarget == nullptr;
        if (target.renderTarget != nullptr) {
            target.renderTarget->MarkWritten(_writeEpoch);
            target.renderTarget->SetGpuDevice(_gpuDevice);
        } else if (_gpuPassOnBackBuffer && _offscreen && _backBufferLayout == VK_IMAGE_LAYOUT_UNDEFINED) {
            _offscreenOutput.RecordFrameBarrier(_commandBuffers[_currentFrame]);
        }
    }

    void VulkanRendererBackend::EndGpuTarget(PassKey<VulkanGpuDevice>) {
        if (_gpuPassOnBackBuffer) {
            _backBufferLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }
        if (!_boundTarget) {
            return;
        }
        VulkanGpuPassKey key;
        key.colorFormat = GetBackBufferFormat();
        key.colorLoadOp = PassLoadOp::Load;
        key.initialLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        key.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        if (const VkRenderPass renderPass = _gpuDevice->GetResources().GetRenderPasses().Get(key); renderPass != VK_NULL_HANDLE) {
            BeginTargetPass(renderPass, {});
        }
    }

    void VulkanRendererBackend::EndFrame() {
        BE_PROFILE_SCOPE("Vulkan::EndFrame");
        Flush();  // before the pass that holds them is closed
        if (!_inSwapchainPass) {
            return;
        }

        const uint32_t frameIdx = _currentFrame;
        VkCommandBuffer cmd = _commandBuffers[frameIdx];

        EndSwapchainPass();
        Optional<std::expected<CaptureOrder, StringView>> capture;
        if (_captureCallback) {
            capture = RecordCapture(cmd);
        }
        _gpuTimer.EndFrame(cmd, frameIdx);
        VkResult endResult = VK_SUCCESS;
        {
            BE_MEM_TAG(Driver);
            endResult = vkEndCommandBuffer(cmd);
        }
        if (!FrameCallSucceeded(endResult, "ending the command buffer")) {
            AbandonFrame(frameIdx);
            return;
        }

        const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSubmitInfo submitInfo{};
        submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submitInfo.commandBufferCount = 1;
        submitInfo.pCommandBuffers    = &cmd;
        // Without a window no image is acquired and none is presented, so there is nothing to wait for or to signal
        if (!_offscreen) {
            submitInfo.waitSemaphoreCount = 1;
            submitInfo.pWaitSemaphores    = &_imageAvailableSemaphores[frameIdx];
            submitInfo.pWaitDstStageMask  = &waitStage;
            submitInfo.signalSemaphoreCount = 1;
            submitInfo.pSignalSemaphores    = &_renderFinishedSemaphores[_currentImageIndex];
        }

        // Reset just before the submit that signals it, never earlier: see AcquireFrame()
        if (!FrameCallSucceeded(vkResetFences(_device.GetDevice(), 1, &_inFlightFences[frameIdx]), "resetting the fence")) {
            AbandonFrame(frameIdx);
            return;
        }

        VkResult submitResult = VK_SUCCESS;
        {
            BE_PROFILE_SCOPE("Vulkan::QueueSubmit");
            BE_MEM_TAG(Driver);
            submitResult = vkQueueSubmit(_device.GetGraphicsQueue(), 1, &submitInfo, _inFlightFences[frameIdx]);
        }
        if (!FrameCallSucceeded(submitResult, "submitting the frame")) {
            AbandonFrame(frameIdx);
            return;
        }

        _gpuTimer.MarkSubmitted(frameIdx);
        _captureOutcome = capture;
        _lastLoggedFailure = VK_SUCCESS;
        _frameAcquired   = false;
        _frameSubmitted  = true;
    }

    bool VulkanRendererBackend::FrameCallSucceeded(VkResult result, StringView what) {
        const VulkanFramePolicy::FrameStep step = VulkanFramePolicy::StepAfter(result);
        if (step == VulkanFramePolicy::FrameStep::Proceed) {
            return true;
        }
        if (step == VulkanFramePolicy::FrameStep::DeviceLost) {
            if (!_deviceLost) {
                LOG_ERROR("VulkanRendererBackend: the device is lost ({} failed), no frame is drawn from now on", what);
            }
            _deviceLost = true;
        } else if (VulkanFramePolicy::IsNewFailure(_lastLoggedFailure, result)) {
            LOG_ERROR("VulkanRendererBackend: {} failed with VkResult {}, the frame is skipped", what, static_cast<int>(result));
        }
        _lastLoggedFailure = result;
        return false;
    }

    void VulkanRendererBackend::AbandonFrame(uint32_t frameIdx) {
        _inSwapchainPass = false;
        _frameAcquired   = false;
        ++_writeEpoch;
        if (_gpuDevice) {
            _gpuDevice->AbandonFrame();
        }
        // The acquired image is still held, so the swapchain is rebuilt to release it
        _swapchainDirty = true;
        if (_deviceLost) {
            return;
        }

        // With a window the image-available semaphore of the slot is still signaled and no submit will wait on it, so the next
        // acquire on it would be invalid; a failed submit may also have left the fence unsignaled. Nothing may be
        // pending on either when they are replaced.
        vkDeviceWaitIdle(_device.GetDevice());
        if (!RemakeSlotSyncObjects(frameIdx)) {
            LOG_ERROR("VulkanRendererBackend: the sync objects of a frame slot could not be made again, no frame is drawn from now on");
            _deviceLost = true;
        }
    }

    bool VulkanRendererBackend::RemakeSlotSyncObjects(uint32_t frameIdx) {
        VkDevice vkDevice = _device.GetDevice();
        VkSemaphore semaphore = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        if ((!_offscreen && !MakeSemaphore(vkDevice, semaphore)) || !MakeSignaledFence(vkDevice, fence)) {
            vkDestroySemaphore(vkDevice, semaphore, nullptr);
            vkDestroyFence(vkDevice, fence, nullptr);
            return false;
        }
        vkDestroySemaphore(vkDevice, _imageAvailableSemaphores[frameIdx], nullptr);
        vkDestroyFence(vkDevice, _inFlightFences[frameIdx], nullptr);
        _imageAvailableSemaphores[frameIdx] = semaphore;
        _inFlightFences[frameIdx] = fence;
        return true;
    }

    VkClearColorValue VulkanRendererBackend::ToClearValue(const Color& color) const {
        constexpr float kChannelScale = 1.0f / 255.0f;
        const auto channel = [this](uint8_t value) {
            const float srgb = static_cast<float>(value) * kChannelScale;
            return _linearColors ? SrgbToLinear(srgb) : srgb;
        };
        return {{channel(color.r), channel(color.g), channel(color.b), static_cast<float>(color.a) * kChannelScale}};
    }

    void VulkanRendererBackend::Clear(const Color& color) {
        _clearColor.Set(ToClearValue(color));
    }

    void VulkanRendererBackend::Present() {
        BE_PROFILE_SCOPE("Vulkan::Present");
        Flush();
        if (_gpuDevice) {
            _gpuDevice->ClosePassAtPresent();
        }
        // A pass left open would keep the frame acquired for good: no swapchain pass opens, EndFrame() submits nothing and
        // every later AcquireFrame() returns early. Closing it lets the frame end as an ordinary one.
        if (_boundTarget) {
            if (!_loggedOpenPassAtPresent) {
                _loggedOpenPassAtPresent = true;
                LOG_ERROR("VulkanRendererBackend: Present() found an offscreen pass still open (SetRenderTarget() without UnsetRenderTarget()), it is closed");
            }
            UnsetRenderTarget();
        }
        // A frame that was acquired but nothing drew into the back buffer still owns a signaled semaphore: it is submitted with an empty pass,
        // which also clears it to the colour of BeginFrame(). After a pass of the GPU device the pass loads the image and leaves it ready
        if (_frameAcquired && !_inSwapchainPass) {
            OpenSwapchainPass();
            if (!_inSwapchainPass) {
                AbandonFrame(_currentFrame);
            }
        }
        EndFrame();

        // A skipped frame (minimized, swapchain out of date) acquired no image and submitted nothing: there is
        // nothing to present, and the frame slot stays as it is
        if (!_frameSubmitted) {
            return;
        }
        _frameSubmitted = false;

        const uint32_t frameIdx = _currentFrame;
        _currentFrame = (_currentFrame + 1) % kMaxFramesInFlight;
        // Before the present, which gives the image away. The callback may have destroyed the backend
        ServeCapture(frameIdx);
        if (_offscreen || !_started) {
            return;
        }
        BE_PROFILE_SCOPE("Vulkan::QueuePresent");
        HandleSwapchainStatus(_swapchain.Present(_device, _renderFinishedSemaphores[_currentImageIndex], _currentImageIndex), SwapchainStage::Present);
    }

    void VulkanRendererBackend::RequestCapture(CaptureCallback callback) {
        // Refused at once, so that the caller has the reason together with its request
        if (const std::expected<CaptureOrder, StringView> order = FindCaptureOrder(); !order) {
            callback(std::unexpected(String(order.error())));
            return;
        }
        // The new request is in place before the old callback runs, which may ask again
        CaptureCallback superseded = std::move(_captureCallback);
        _captureCallback = std::move(callback);
        if (superseded) {
            superseded(std::unexpected(String("the capture was replaced by a newer request")));
        }
    }

    std::expected<CaptureOrder, StringView> VulkanRendererBackend::FindCaptureOrder() const {
        if (!_started) {
            return std::unexpected(StringView("the Vulkan backend is not started"));
        }
        // The offscreen image is always made to be copied from
        return ChooseCaptureOrder(_offscreen ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : _swapchain.GetImageUsage(), GetBackBufferFormat());
    }

    std::expected<CaptureOrder, StringView> VulkanRendererBackend::RecordCapture(VkCommandBuffer cmd) {
        // Asked again: a swapchain rebuilt since the request may not allow what the one before did
        const std::expected<CaptureOrder, StringView> order = FindCaptureOrder();
        if (!order) {
            return order;
        }
        const VkImage image = _offscreen ? _offscreenOutput.GetImage() : _swapchain.GetImage(_currentImageIndex);
        if (!_readback.RecordCopy(_device, cmd, image, GetBackBufferExtent(), GetBackBufferFinalLayout())) {
            return std::unexpected(StringView("there is no memory for the captured picture"));
        }
        return order;
    }

    void VulkanRendererBackend::ServeCapture(uint32_t frameIdx) {
        if (!_captureOutcome) {
            return;
        }
        BE_PROFILE_SCOPE("Vulkan::ServeCapture");
        const std::expected<CaptureOrder, StringView> outcome = *_captureOutcome;
        _captureOutcome.reset();
        CaptureCallback callback = std::move(_captureCallback);
        if (!callback) {
            return;
        }
        if (!outcome) {
            callback(std::unexpected(String(outcome.error())));
            return;
        }
        if (!FrameCallSucceeded(vkWaitForFences(_device.GetDevice(), 1, &_inFlightFences[frameIdx], VK_TRUE, VulkanFramePolicy::kFenceTimeoutNs), "waiting for the captured frame")) {
            callback(std::unexpected(String("the GPU did not finish the captured frame")));
            return;
        }
        // What the alpha of a window's image holds is not on the screen: the compositor takes the image as opaque
        callback(_readback.ReadPixels(*outcome, !_offscreen));
    }

    VkCommandBuffer VulkanRendererBackend::GetCurrentCommandBuffer() const {
        return _commandBuffers[_currentFrame];
    }

    bool VulkanRendererBackend::CreateCommandPool() {
        VkCommandPoolCreateInfo poolInfo{};
        poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        poolInfo.queueFamilyIndex = _device.GetQueueFamilies().graphicsFamily;

        return vkCreateCommandPool(_device.GetDevice(), &poolInfo, nullptr, &_commandPool) == VK_SUCCESS;
    }

    bool VulkanRendererBackend::CreateCommandBuffers() {
        _commandBuffers.resize(kMaxFramesInFlight);

        VkCommandBufferAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocInfo.commandPool = _commandPool;
        allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocInfo.commandBufferCount = static_cast<uint32_t>(_commandBuffers.size());

        return vkAllocateCommandBuffers(_device.GetDevice(), &allocInfo, _commandBuffers.data()) == VK_SUCCESS;
    }

    bool VulkanRendererBackend::CreateSyncObjects() {
        _imageAvailableSemaphores.resize(kMaxFramesInFlight);
        _inFlightFences.resize(kMaxFramesInFlight);

        for (int i = 0; i < kMaxFramesInFlight; ++i) {
            if ((!_offscreen && !MakeSemaphore(_device.GetDevice(), _imageAvailableSemaphores[i])) ||
                !MakeSignaledFence(_device.GetDevice(), _inFlightFences[i])) {
                return false;
            }
        }
        return _offscreen || RemakeRenderFinishedSemaphores();
    }

    bool VulkanRendererBackend::RemakeRenderFinishedSemaphores() {
        VkDevice vkDevice = _device.GetDevice();
        Vector<VkSemaphore> semaphores(_swapchain.GetImageCount(), VK_NULL_HANDLE);
        for (VkSemaphore& semaphore : semaphores) {
            if (!MakeSemaphore(vkDevice, semaphore)) {
                for (const VkSemaphore made : semaphores) {
                    vkDestroySemaphore(vkDevice, made, nullptr);
                }
                return false;
            }
        }
        // The caller has waited for the device to be idle, so nothing is pending on the old ones
        for (const VkSemaphore old : _renderFinishedSemaphores) {
            vkDestroySemaphore(vkDevice, old, nullptr);
        }
        _renderFinishedSemaphores = std::move(semaphores);
        return true;
    }

    // =========================================================================
    // Event handlers (translate engine render events to Vulkan calls)
    // =========================================================================

    bool VulkanRendererBackend::ResolveScissor(VkRect2D& scissor) const {
        scissor = VkRect2D{{0, 0}, _currentExtent};
        const Optional<Rect> clip = GetClipRect();
        if (!clip) {
            return true;
        }
        const Optional<VkRect2D> clipped = ScissorWithin(*clip, _currentExtent);
        scissor = clipped.value_or(scissor);
        return clipped.has_value();
    }

    void VulkanRendererBackend::WarnIfBlendModeIgnored(BlendMode mode) {
        if (_blendWarned || mode == BlendMode::Alpha) {
            return;
        }
        _blendWarned = true;
        LOG_WARNING("VulkanRendererBackend: the blend mode {} is not implemented, so straight alpha is used", EnumUtils<BlendMode>::ToString(mode));
    }

    void VulkanRendererBackend::DrawFilledRect(float x, float y, float w, float h, const Color& color) {
        if (!EnsureDrawPass()) {
            return;
        }
        WarnIfBlendModeIgnored(GetBlendMode());
        VkRect2D scissor{};
        if (!ResolveScissor(scissor)) {
            return;
        }
        if (IsBatchingEnabled()) {
            BatchRect(x, y, w, h, color);
            return;
        }
        const Rect rect = GetViewTransform().ToOutput(x, y, w, h);
        _rectPipeline.Draw(_commandBuffers[_currentFrame], rect.x, rect.y, rect.w, rect.h, ApplyOpacity(color), _currentExtent, scissor);
        CountDraw(nullptr, kQuadTriangles);
    }

    void VulkanRendererBackend::DrawTexture(ITexture& texture, const Rect* srcRect, float dstX, float dstY, float dstW, float dstH, const Color& tint) {
        if (!EnsureDrawPass()) {
            return;
        }
        WarnIfBlendModeIgnored(GetBlendMode());

        auto* vkTexture = dynamic_cast<VulkanTexture*>(&texture);
        if (!vkTexture || vkTexture->GetDescriptorSet() == VK_NULL_HANDLE) {
            return;
        }

        VkRect2D scissor{};
        if (!ResolveScissor(scissor)) {
            return;
        }
        if (IsBatchingEnabled()) {
            BatchTexture(texture, srcRect, dstX, dstY, dstW, dstH, tint);
            return;
        }

        float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
        if (srcRect && !srcRect->IsEmpty()) {
            const float texW = vkTexture->GetWidth();
            const float texH = vkTexture->GetHeight();
            if (texW > 0.0f && texH > 0.0f) {
                u0 = srcRect->x / texW;
                v0 = srcRect->y / texH;
                u1 = (srcRect->x + srcRect->w) / texW;
                v1 = (srcRect->y + srcRect->h) / texH;
            }
        }

        const Rect dst = GetViewTransform().ToOutput(dstX, dstY, dstW, dstH);

        constexpr float kColorScale = 1.0f / 255.0f;
        const Color faded = ApplyOpacity(tint);
        VulkanTexturePipeline::PushConstants pc{};
        pc.dstX    = dst.x;
        pc.dstY    = dst.y;
        pc.dstW    = dst.w;
        pc.dstH    = dst.h;
        pc.u0      = u0;
        pc.v0      = v0;
        pc.u1      = u1;
        pc.v1      = v1;
        pc.tintR   = static_cast<float>(faded.r) * kColorScale;
        pc.tintG   = static_cast<float>(faded.g) * kColorScale;
        pc.tintB   = static_cast<float>(faded.b) * kColorScale;
        pc.tintA   = static_cast<float>(faded.a) * kColorScale;
        pc.screenW = static_cast<float>(_currentExtent.width);
        pc.screenH = static_cast<float>(_currentExtent.height);

        _texturePipeline.Draw(_commandBuffers[_currentFrame], vkTexture->GetDescriptorSet(), pc, scissor);
        CountDraw(&texture, kQuadTriangles);
    }

    VkDescriptorSet VulkanRendererBackend::GetWhiteTextureDescriptorSet() {
        if (!_whiteTexture) {
            constexpr uint8_t kWhiteTexel[4] = {255, 255, 255, 255};
            _whiteTexture = CreateTexture(kWhiteTexel, 1, 1);
        }
        const auto* white = static_cast<const VulkanTexture*>(_whiteTexture.Get());
        return white ? white->GetDescriptorSet() : VK_NULL_HANDLE;
    }

    bool VulkanRendererBackend::CanDrawTexture(const ITexture& texture) const {
        const auto* vkTexture = dynamic_cast<const VulkanTexture*>(&texture);
        return vkTexture != nullptr && vkTexture->GetDescriptorSet() != VK_NULL_HANDLE;
    }

    void VulkanRendererBackend::SubmitBatch(const RenderBatch& batch) {
        // A skipped frame has no pass: the batch is dropped like every other draw of it
        if (!EnsureDrawPass()) {
            return;
        }
        WarnIfBlendModeIgnored(batch.blend);
        VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
        if (batch.texture) {
            const auto* vkTexture = dynamic_cast<const VulkanTexture*>(batch.texture.Get());
            descriptorSet = vkTexture ? vkTexture->GetDescriptorSet() : VK_NULL_HANDLE;
        } else {
            descriptorSet = GetWhiteTextureDescriptorSet();
        }
        if (descriptorSet == VK_NULL_HANDLE) {
            return;
        }
        // The vertices are in output pixels with the opacity applied already
        RecordGeometry(descriptorSet, {batch.vertices.data(), batch.vertices.size()}, {batch.indices.data(), batch.indices.size()}, 0.0f, 0.0f, ViewTransform{}, false);
    }

    void VulkanRendererBackend::DrawGeometry(ITexture* texture, Span<const GeometryVertex> vertices, Span<const int> indices, float translateX, float translateY) {
        Flush(BatchBreak::Unbatched);  // not batched, so the quads before it are drawn first
        if (!EnsureDrawPass()) {
            return;
        }
        WarnIfBlendModeIgnored(GetBlendMode());
        if (vertices.empty() || indices.size() < kIndicesPerTriangle) {
            return;
        }

        // A texture of another backend draws nothing, as in DrawTexture()
        VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
        if (texture) {
            const auto* vkTexture = dynamic_cast<const VulkanTexture*>(texture);
            descriptorSet = vkTexture ? vkTexture->GetDescriptorSet() : VK_NULL_HANDLE;
        } else {
            descriptorSet = GetWhiteTextureDescriptorSet();
        }
        if (descriptorSet == VK_NULL_HANDLE) {
            return;
        }

        const int vertexCount = static_cast<int>(vertices.size());
        for (const int index : indices) {
            if (index < 0 || index >= vertexCount) {
                LOG_ERROR("VulkanRendererBackend: DrawGeometry got the index {} for {} vertices, so nothing is drawn", index, vertexCount);
                return;
            }
        }

        if (const size_t triangles = RecordGeometry(descriptorSet, vertices, indices, translateX, translateY, GetViewTransform(), true); triangles > 0) {
            CountDraw(texture, triangles);
        }
    }

    size_t VulkanRendererBackend::RecordGeometry(VkDescriptorSet descriptorSet, Span<const GeometryVertex> vertices, Span<const int> indices, float translateX, float translateY,
                                                 const ViewTransform& view, bool fade) {
        VkRect2D scissor{};
        if (!ResolveScissor(scissor)) {
            return 0;
        }

        // Only whole triangles are drawn, as in the SDL backend
        const size_t indexCount = indices.size() - indices.size() % kIndicesPerTriangle;
        VulkanGeometryBuffer::Allocation allocation;
        const size_t vertexBytes = vertices.size() * sizeof(VulkanGeometryPipeline::Vertex);
        const size_t indexBytes = indexCount * sizeof(uint32_t);
        if (!_geometryBuffer.Allocate(_currentFrame, vertexBytes, indexBytes, allocation)) {
            return 0;
        }

        auto* out = static_cast<VulkanGeometryPipeline::Vertex*>(allocation.vertices);
        for (size_t i = 0; i < vertices.size(); ++i) {
            const GeometryVertex& vertex = vertices[i];
            const Color color = fade ? ApplyOpacity(vertex.color) : vertex.color;
            const float x = (vertex.x + translateX) * view.scale + view.offsetX;
            const float y = (vertex.y + translateY) * view.scale + view.offsetY;
            out[i] = {x, y, color.r, color.g, color.b, color.a, vertex.u, vertex.v};
        }
        auto* outIndices = static_cast<uint32_t*>(allocation.indices);
        for (size_t i = 0; i < indexCount; ++i) {
            outIndices[i] = static_cast<uint32_t>(indices[i]);
        }
        CountGeometryUpload(vertexBytes + indexBytes);

        _geometryPipeline.Draw(_commandBuffers[_currentFrame], descriptorSet, allocation.buffer, allocation.vertexOffset, allocation.indexOffset, static_cast<uint32_t>(indexCount), _currentExtent,
                               scissor);
        return indexCount / kIndicesPerTriangle;
    }

    IntrusivePtr<ITexture> VulkanRendererBackend::CreateTexture(const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips) {
        BE_PROFILE_SCOPE("Vulkan::CreateTexture");
        if (!rgba || width == 0 || height == 0) {
            return {};
        }
        auto texture = VulkanTextureUpload::Upload(*this, TexturePaths::memory, rgba, width, height, mips);
        if (texture->GetState() != ResourceState::Loaded) {
            return {};
        }
        return texture;
    }

    IntrusivePtr<IRenderTarget> VulkanRendererBackend::CreateRenderTarget(uint32_t width, uint32_t height) {
        auto target = New<VulkanRenderTarget>();
        // Without a window there is no ImGui backend to show the target
        if (!target->Initialize(_device, GetBackBufferFormat(), width, height, !_offscreen)) {
            LOG_ERROR("VulkanRendererBackend: CreateRenderTarget failed");
            return {};
        }
        return target;
    }

    void VulkanRendererBackend::SetRenderTarget(IRenderTarget* target) {
        BE_PROFILE_SCOPE("Vulkan::SetRenderTarget");
        Flush();  // into the pass it was drawn in
        // The colour of a Clear() is for this pass even when it is skipped: it must not wait for a later pass of another target
        const VkClearColorValue clearColor = _clearColor.Take();
        // No open frame (minimized, swapchain out of date): the offscreen draws are skipped like everything else
        if (!_frameAcquired) {
            return;
        }
        if (IsGpuPassOpen()) {
            LOG_ERROR("VulkanRendererBackend: SetRenderTarget() inside a pass of the GPU device does nothing (end the pass first)");
            return;
        }
        ASSERT(!_boundTarget && !_inSwapchainPass);
        _boundTarget = IntrusivePtr<VulkanRenderTarget>(static_cast<VulkanRenderTarget*>(target));
        BeginTargetPass(_boundTarget->GetRenderPass(), clearColor);
    }

    void VulkanRendererBackend::BeginTargetPass(VkRenderPass renderPass, const VkClearColorValue& clearColor) {
        VkCommandBuffer cmd = _commandBuffers[_currentFrame];

        VkClearValue clearValue{};
        clearValue.color = clearColor;

        const VkExtent2D ext = _boundTarget->GetExtent();

        VkRenderPassBeginInfo rpInfo{};
        rpInfo.sType           = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpInfo.renderPass      = renderPass;
        rpInfo.framebuffer     = _boundTarget->GetFramebuffer();
        rpInfo.renderArea      = {{0, 0}, ext};
        rpInfo.clearValueCount = 1;
        rpInfo.pClearValues    = &clearValue;

        {
            BE_MEM_TAG(Driver);
            vkCmdBeginRenderPass(cmd, &rpInfo, VK_SUBPASS_CONTENTS_INLINE);
        }

        VkViewport vp{};
        vp.x        = 0.0f;
        vp.y        = 0.0f;
        vp.width    = static_cast<float>(ext.width);
        vp.height   = static_cast<float>(ext.height);
        vp.minDepth = 0.0f;
        vp.maxDepth = 1.0f;
        vkCmdSetViewport(cmd, 0, 1, &vp);

        VkRect2D scissor{{0, 0}, ext};
        vkCmdSetScissor(cmd, 0, 1, &scissor);

        _boundTarget->MarkWritten(_writeEpoch);
        _currentExtent   = ext;
        _inOffscreenPass = true;
    }

    void VulkanRendererBackend::EndTargetPass() {
        // The pass leaves the image ready to be sampled by what comes after it
        {
            BE_MEM_TAG(Driver);
            vkCmdEndRenderPass(_commandBuffers[_currentFrame]);
        }
        _inOffscreenPass = false;
    }

    void VulkanRendererBackend::UnsetRenderTarget() {
        BE_PROFILE_SCOPE("Vulkan::UnsetRenderTarget");
        Flush();  // before the offscreen pass is closed
        if (!_boundTarget) {
            return;
        }
        if (IsGpuPassOpen()) {
            LOG_ERROR("VulkanRendererBackend: UnsetRenderTarget() inside a pass of the GPU device (end the pass first); the target is unbound");
        }
        if (_inOffscreenPass) {
            EndTargetPass();
        }
        _boundTarget = {};
        _currentExtent = GetBackBufferExtent();  // the output size is the back buffer's again, also before its pass opens
    }

    void VulkanRendererBackend::OnNewFrame() {
        AcquireFrame();
    }

    void VulkanRendererBackend::OnRenderPresent() {
        Present();
    }

    void VulkanRendererBackend::OnWindowEvent(const SDLEvents::WindowEvent& event) {
        // The per-frame comparison of the pixel size is the safety net for a driver that reports nothing
        if (event.window.type == SDL_EVENT_WINDOW_RESIZED || event.window.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
            _swapchainDirty = true;
        }
    }

    void VulkanRendererBackend::OnImGuiInit() {
        const auto& window = CoreManager::GetMainWindow();
        if (!window) {
            return;
        }
        auto* sdlWindow = dynamic_cast<SDLMainWindow*>(window.Get());
        if (!sdlWindow) {
            return;
        }
        ImGui_ImplSDL3_InitForVulkan(sdlWindow->GetSDLWindow());

        ImGui_ImplVulkan_InitInfo vulkanInfo{};
        vulkanInfo.ApiVersion = VK_API_VERSION_1_0;
        vulkanInfo.Instance = _device.GetInstance();
        vulkanInfo.PhysicalDevice = _device.GetPhysicalDevice();
        vulkanInfo.Device = _device.GetDevice();
        vulkanInfo.QueueFamily = _device.GetQueueFamilies().graphicsFamily;
        vulkanInfo.Queue = _device.GetGraphicsQueue();
        vulkanInfo.MinImageCount = kMaxFramesInFlight;
        vulkanInfo.ImageCount = kMaxFramesInFlight;
        vulkanInfo.DescriptorPoolSize = 1000;
        vulkanInfo.PipelineInfoMain.RenderPass = _swapchain.GetRenderPass();
        vulkanInfo.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;

        // ImGui's vertex colours are sRGB values and the swapchain is an sRGB attachment, so the vertex shader turns
        // them linear. The backend has one shader pair for the main window and the floating ones, so those ask for an
        // sRGB swapchain too: the backend reads the format from PipelineRenderingCreateInfo even without dynamic
        // rendering (UseDynamicRendering stays false, the render pass is made from the chosen format).
        const ImGuiColorMode colorMode = ChooseImGuiColorMode(_swapchain.GetImageFormat());
        if (colorMode == ImGuiColorMode::Linearize) {
            vulkanInfo.CustomShaderVertCreateInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
            vulkanInfo.CustomShaderVertCreateInfo.codeSize = kImGuiVertSpvSize;
            vulkanInfo.CustomShaderVertCreateInfo.pCode = kImGuiVertSpv;
            _imguiViewportFormat = ImGuiViewportFormat(colorMode);
            vulkanInfo.PipelineInfoForViewports.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
            vulkanInfo.PipelineInfoForViewports.PipelineRenderingCreateInfo.pColorAttachmentFormats = &_imguiViewportFormat;
        }
        LOG_INFO("VulkanRendererBackend: ImGui colour mode {}", EnumUtils<ImGuiColorMode>::ToString(colorMode));
        ImGui_ImplVulkan_Init(&vulkanInfo);
    }

    void VulkanRendererBackend::OnImGuiShutdown() {
        ImGui_ImplVulkan_Shutdown();
    }

    void VulkanRendererBackend::OnImGuiNewFrame() {
        BE_PROFILE_SCOPE("Vulkan::ImGuiNewFrame");
        ImGui_ImplSDL3_NewFrame();
        ImGui_ImplVulkan_NewFrame();
    }

    void VulkanRendererBackend::OnImGuiRender() {
        BE_PROFILE_SCOPE("Vulkan::ImGuiRender");
        Flush();  // ImGui's commands follow what the scene drew
        // The ImGui draw is the first thing into the back buffer in a frame with nothing else drawn. A skipped frame has no command buffer
        // to record into, and an open offscreen pass is not the back buffer.
        if (_frameAcquired && !_inSwapchainPass && !_boundTarget && !IsGpuPassOpen()) {
            OpenSwapchainPass();
        }
        if (!_inSwapchainPass) {
            return;
        }
        ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), GetCurrentCommandBuffer());
    }

}  // namespace BECore
