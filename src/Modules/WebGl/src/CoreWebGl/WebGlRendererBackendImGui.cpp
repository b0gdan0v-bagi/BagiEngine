#include <BECore/Logger/LogEvent.h>
#include <CoreSDL/ImGuiDrawData.h>
#include <CoreWebGl/WebGlRendererBackend.h>
#include <SDL3/SDL_video.h>
#include <backends/imgui_impl_sdl3.h>
#include <imgui.h>

namespace BECore {

    void WebGlRendererBackend::OnImGuiInit() {
        // Without a window ImGui has nothing to take its input from
        if (!_window) {
            return;
        }
        _imguiPlatformStarted = ImGui_ImplSDL3_InitForOpenGL(_window, _context);
        if (!_imgui.Start(_maxTextureSide)) {
            LOG_ERROR("WebGlRendererBackend: ImGui is not drawn");
        }
    }

    void WebGlRendererBackend::OnImGuiNewFrame() {
        BE_PROFILE_SCOPE("WebGl::ImGuiNewFrame");
        if (_imgui.IsStarted()) {
            ImGui_ImplSDL3_NewFrame();
        }
    }

    void WebGlRendererBackend::OnImGuiRender() {
        BE_PROFILE_SCOPE("WebGl::ImGuiRender");
        Flush();  // ImGui's draws follow what the scene drew
        if (!_imgui.IsStarted() || !_inFrame || _output.GetTarget() || _gpuDevice->IsPassOpen()) {
            return;
        }
        ImDrawData* drawData = ImGui::GetDrawData();
        // Clears a back buffer that nothing has written, as the first 2D draw would
        if (!drawData || !EnsureDrawPass()) {
            return;
        }
        _imgui.Render(*drawData, _drawTarget->framebuffer);
        // ImGui left its own state: the next 2D draw sets its output up afresh
        EndDrawPass();
    }

    void WebGlRendererBackend::OnImGuiShutdown() {
        // The widget that showed the target is gone with the UI, so nobody waits for its picture
        _output.EndTargetCapture();
        ShutdownImGui();
    }

    void WebGlRendererBackend::ShutdownImGui() {
        _imgui.Stop();
        // Apart from the renderer: its start can fail after the platform backend's
        StopImGuiSdlPlatform(_imguiPlatformStarted);
    }

}  // namespace BECore
