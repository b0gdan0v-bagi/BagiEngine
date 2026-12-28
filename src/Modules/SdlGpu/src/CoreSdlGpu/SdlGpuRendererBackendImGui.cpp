#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <CoreSdlGpu/SdlGpuFormats.h>
#include <CoreSdlGpu/SdlGpuImGuiPipeline.h>
#include <CoreSdlGpu/SdlGpuRendererBackend.h>
#include <CoreSdlGpu/SdlGpuSwapchainPolicy.h>
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_video.h>
#include <backends/imgui_impl_sdl3.h>
#include <backends/imgui_impl_sdlgpu3.h>
#include <imgui.h>

namespace BECore {

    void SdlGpuRendererBackend::OnImGuiInit() {
        // Without a window ImGui has nothing to take its input from
        if (!_window) {
            return;
        }
        ImGui_ImplSDL3_InitForSDLGPU(_window);
        ImGui_ImplSDLGPU3_InitInfo info{};
        info.Device = _device;
        info.ColorTargetFormat = kSdlGpuColorFormat;
        info.SwapchainComposition = SdlGpuSwapchainPolicy::kComposition;
        info.PresentMode = static_cast<SDL_GPUPresentMode>(_presentMode);
        ImGui_ImplSDLGPU3_Init(&info);
        _imguiStarted = true;

        const SDL_GPUTextureFormat windowFormat = SDL_GetGPUSwapchainTextureFormat(_device, _window);
        _imguiWindowFormat = static_cast<uint32_t>(windowFormat);
        _imguiPipeline = CreateSdlGpuImGuiPipeline(*_device, _driver, kSdlGpuColorFormat);
        _imguiWindowPipeline = CreateSdlGpuImGuiPipeline(*_device, _driver, windowFormat);
        if (!_imguiPipeline || !_imguiWindowPipeline) {
            // The back buffer then gets the upstream pipeline, a window outside the main one nothing
            LOG_ERROR("SdlGpuRendererBackend: no ImGui pipeline of the engine, ImGui's colours come out too light: {}", SDL_GetError());
        }
        // The upstream handler draws with the upstream pipeline, which writes sRGB values into an sRGB swapchain as linear ones
        ImGui::GetPlatformIO().Renderer_RenderWindow = &SdlGpuRendererBackend::RenderImGuiViewport;
    }

    void SdlGpuRendererBackend::OnImGuiNewFrame() {
        BE_PROFILE_SCOPE("SdlGpu::ImGuiNewFrame");
        if (!_imguiStarted) {
            return;
        }
        ImGui_ImplSDL3_NewFrame();
        ImGui_ImplSDLGPU3_NewFrame();
    }

    void SdlGpuRendererBackend::OnImGuiRender() {
        BE_PROFILE_SCOPE("SdlGpu::ImGuiRender");
        Flush();  // ImGui's commands follow what the scene drew
        // A skipped frame has no command buffer
        if (!_imguiStarted || !_commands || _boundTarget || _gpuDevice->IsPassOpen()) {
            return;
        }
        // ImGui submits its windows outside the main one right after this event, and they sample the targets this frame drew into: Present()
        // would submit those passes too late. The list is complete since ImGui::Render()
        if (ImGui::GetPlatformIO().Viewports.Size > 1) {
            SubmitOffscreenPart();
            if (!_commands) {
                return;
            }
        }
        ImDrawData* drawData = ImGui::GetDrawData();
        // The upload is a copy pass, which SDL begins only outside a render pass
        EndDrawPass();
        ImGui_ImplSDLGPU3_PrepareDrawData(drawData, _commands);
        if (!EnsureDrawPass()) {
            return;
        }
        ImGui_ImplSDLGPU3_RenderDrawData(drawData, _commands, _drawPass, _imguiPipeline);
        // ImGui bound its own state: the next 2D draw opens a pass that the painter and the device know to be new
        EndDrawPass();
    }

    void SdlGpuRendererBackend::OnImGuiShutdown() {
        // The widget that showed the target is gone with the UI, so nobody waits for its picture
        if (_capture.target) {
            _capture.Answer(std::unexpected(String("ImGui was shut down before the capture was taken")));
        }
        ShutdownImGui();
    }

    void SdlGpuRendererBackend::ShutdownImGui() {
        if (!_imguiStarted) {
            return;
        }
        // Closes the windows outside the main one too
        ImGui_ImplSDLGPU3_Shutdown();
        if (ImGui::GetIO().BackendPlatformUserData) {
            ImGui_ImplSDL3_Shutdown();
        }
        if (_imguiPipeline) {
            SDL_ReleaseGPUGraphicsPipeline(_device, _imguiPipeline);
            _imguiPipeline = nullptr;
        }
        if (_imguiWindowPipeline) {
            SDL_ReleaseGPUGraphicsPipeline(_device, _imguiWindowPipeline);
            _imguiWindowPipeline = nullptr;
        }
        _loggedImGuiWindow = false;
        _imguiStarted = false;
    }

    void SdlGpuRendererBackend::RenderImGuiViewport(ImGuiViewport* viewport, void* /*renderArgument*/) {
        // ImGui hands its handlers no pointer of the caller's
        if (auto* backend = dynamic_cast<SdlGpuRendererBackend*>(CoreManager::GetRenderer().Get())) {
            backend->DrawImGuiViewport(*viewport);
        }
    }

    void SdlGpuRendererBackend::DrawImGuiViewport(ImGuiViewport& viewport) {
        BE_PROFILE_SCOPE("SdlGpu::ImGuiViewport");
        SDL_Window* window = SDL_GetWindowFromID(static_cast<SDL_WindowID>(reinterpret_cast<uintptr_t>(viewport.PlatformHandle)));
        // A window the upstream backend could not claim, or gave no linear sRGB swapchain, reports another format
        if (!window || !_imguiWindowPipeline || static_cast<uint32_t>(SDL_GetGPUSwapchainTextureFormat(_device, window)) != _imguiWindowFormat) {
            if (!_loggedImGuiWindow) {
                _loggedImGuiWindow = true;
                LOG_ERROR("SdlGpuRendererBackend: a window of ImGui outside the main one cannot be drawn into");
            }
            return;
        }
        SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(_device);
        if (!commands) {
            if (_frameFailures.Fail()) {
                LOG_ERROR("SdlGpuRendererBackend: no command buffer for a window of ImGui: {}", SDL_GetError());
            }
            return;
        }
        SDL_GPUTexture* swapchain = nullptr;
        // No wait: a window with no image to give keeps its picture
        if (SDL_AcquireGPUSwapchainTexture(commands, window, &swapchain, nullptr, nullptr) && swapchain) {
            ImGui_ImplSDLGPU3_PrepareDrawData(viewport.DrawData, commands);
            SDL_GPUColorTargetInfo target{};
            target.texture = swapchain;
            target.clear_color = SDL_FColor{0.0f, 0.0f, 0.0f, 1.0f};
            target.load_op = SDL_GPU_LOADOP_CLEAR;
            target.store_op = SDL_GPU_STOREOP_STORE;
            if (SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &target, 1, nullptr)) {
                ImGui_ImplSDLGPU3_RenderDrawData(viewport.DrawData, commands, pass, _imguiWindowPipeline);
                SDL_EndGPURenderPass(pass);
            }
        }
        SDL_SubmitGPUCommandBuffer(commands);
    }

}  // namespace BECore
