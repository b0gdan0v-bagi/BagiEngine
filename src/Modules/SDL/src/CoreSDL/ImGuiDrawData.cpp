#include "ImGuiDrawData.h"

#include <backends/imgui_impl_sdl3.h>

namespace BECore {

    namespace {

        constexpr ImGuiBackendFlags kBackendFlags = ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures;

    }  // namespace

    ImGuiConstants MakeImGuiConstants(const ImDrawData& drawData) {
        ImGuiConstants constants;
        constants.scale = ImVec2(2.0f / drawData.DisplaySize.x, 2.0f / drawData.DisplaySize.y);
        constants.translation = ImVec2(-1.0f - drawData.DisplayPos.x * constants.scale.x, -1.0f - drawData.DisplayPos.y * constants.scale.y);
        return constants;
    }

    Optional<GpuPixelRect> ImGuiScissor(const ImDrawData& drawData, const ImDrawCmd& command, uint32_t width, uint32_t height) {
        const float left = (command.ClipRect.x - drawData.DisplayPos.x) * drawData.FramebufferScale.x;
        const float top = (command.ClipRect.y - drawData.DisplayPos.y) * drawData.FramebufferScale.y;
        const float right = (command.ClipRect.z - drawData.DisplayPos.x) * drawData.FramebufferScale.x;
        const float bottom = (command.ClipRect.w - drawData.DisplayPos.y) * drawData.FramebufferScale.y;
        // Rounded outwards, a clip inverted within one pixel would cover it
        if (right <= left || bottom <= top) {
            return {};
        }
        return ScissorInTarget(Rect{left, top, right - left, bottom - top}, width, height);
    }

    void StartImGuiBackend(const char* name, uint32_t maxTextureSide) {
        ImGuiIO& io = ImGui::GetIO();
        io.BackendRendererName = name;
        io.BackendFlags |= kBackendFlags;
        ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
        platformIo.Renderer_TextureMaxWidth = static_cast<int>(maxTextureSide);
        platformIo.Renderer_TextureMaxHeight = static_cast<int>(maxTextureSide);
    }

    void StopImGuiBackend() {
        ImGuiIO& io = ImGui::GetIO();
        io.BackendRendererName = nullptr;
        io.BackendFlags &= ~kBackendFlags;
        ImGui::GetPlatformIO().ClearRendererHandlers();
    }

    void StopImGuiSdlPlatform(bool& started) {
        if (started && ImGui::GetCurrentContext() && ImGui::GetIO().BackendPlatformUserData) {
            ImGui_ImplSDL3_Shutdown();
        }
        started = false;
    }

}  // namespace BECore
