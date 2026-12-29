#pragma once

#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <imgui.h>

/// What the engine's own ImGui renderers, those of the backends ImGui ships none for, do alike with ImGui's draw data
namespace BECore {

    /// The vertex locations of ImGui.slang
    inline constexpr uint32_t kImGuiPositionLocation = 0;
    inline constexpr uint32_t kImGuiUvLocation = 1;
    inline constexpr uint32_t kImGuiColorLocation = 2;

    /// The block of ImGui.slang: takes a vertex of ImGui to clip space, the top of the display at y = -1
    struct ImGuiConstants {
        ImVec2 scale;
        ImVec2 translation;
    };

    [[nodiscard]] ImGuiConstants MakeImGuiConstants(const ImDrawData& drawData);

    /// The scissor of @p command in a target of @p width x @p height pixels whose row 0 is ImGui's top. Nothing when the command draws no
    /// pixel of it, an empty or inverted clip included
    [[nodiscard]] Optional<GpuPixelRect> ImGuiScissor(const ImDrawData& drawData, const ImDrawCmd& command, uint32_t width, uint32_t height);

    /// Tells the current ImGui context that the renderer @p name carries out texture requests, takes vertex offsets and makes textures with
    /// sides up to @p maxTextureSide. The context keeps the pointer of @p name
    void StartImGuiBackend(const char* name, uint32_t maxTextureSide);

    /// Takes back what StartImGuiBackend() told the current context
    void StopImGuiBackend();

    /// Shuts down the SDL3 platform backend if @p started and the current context still has it, and clears @p started. After the renderer's
    /// backend
    void StopImGuiSdlPlatform(bool& started);

}  // namespace BECore
