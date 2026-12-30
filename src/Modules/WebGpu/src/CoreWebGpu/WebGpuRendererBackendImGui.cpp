#include <BECore/Logger/LogEvent.h>
#include <CoreSDL/ImGuiDrawData.h>
#include <CoreWebGpu/WebGpuRendererBackend.h>
#include <backends/imgui_impl_sdl3.h>
#include <imgui.h>

namespace BECore {

    void WebGpuRendererBackend::OnImGuiInit() {
        // Without a window ImGui has nothing to take its input from
        if (!_window) {
            return;
        }
        _imguiPlatformStarted = ImGui_ImplSDL3_InitForOther(_window);
        WGPULimits limits = WGPU_LIMITS_INIT;
        // The start has read them once already
        if (wgpuDeviceGetLimits(_device.get(), &limits) != WGPUStatus_Success || !_imgui.Start(_device.get(), limits, _resources)) {
            LOG_ERROR("WebGpuRendererBackend: ImGui is not drawn");
        }
    }

    void WebGpuRendererBackend::OnImGuiNewFrame() {
        BE_PROFILE_SCOPE("WebGpu::ImGuiNewFrame");
        if (_imgui.IsStarted()) {
            ImGui_ImplSDL3_NewFrame();
        }
    }

    void WebGpuRendererBackend::OnImGuiRender() {
        BE_PROFILE_SCOPE("WebGpu::ImGuiRender");
        Flush();  // ImGui's draws follow what the scene drew
        if (!_imgui.IsStarted() || _output.GetTarget() || _gpuDevice->IsPassOpen()) {
            return;
        }
        ImDrawData* drawData = ImGui::GetDrawData();
        // Clears a back buffer that nothing has written, as the first 2D draw would
        if (!drawData || !EnsureDrawPass()) {
            return;
        }
        _imgui.Render(*drawData, _queue.get(), _drawPass.get(), _width, _height);
        // ImGui left its own state: the next 2D draw sets its pass up afresh
        EndDrawPass();
    }

    void WebGpuRendererBackend::OnImGuiShutdown() {
        // The widget that showed the target is gone with the UI, so nobody waits for its picture
        _output.EndTargetCapture();
        ShutdownImGui();
    }

    void WebGpuRendererBackend::ShutdownImGui() {
        _imgui.Stop();
        // Apart from the renderer: its start can fail after the platform backend's
        StopImGuiSdlPlatform(_imguiPlatformStarted);
    }

}  // namespace BECore
