#pragma once

#include <CoreWebGl/WebGlFrameGeometry.h>
#include <cstdint>

struct ImDrawData;
struct ImTextureData;

namespace BECore {

    /**
     * ImGui's renderer on WebGL 2, with the program of ImGui.slang: ImGui's vertex colours are sRGB values and the target is sRGB, so the
     * program makes them linear. It carries out ImGui's texture requests (ImGuiBackendFlags_RendererHasTextures) and no platform windows,
     * which a page has none of. Every call needs the current ImGui context and the current GL context; the object holds GL names from a
     * successful Start() to Stop(). Main thread only.
     */
    class WebGlImGuiRenderer {
    public:
        /// Links the program and tells ImGui what the renderer does, with textures of sides up to @p maxTextureSide. False (logged) leaves
        /// nothing behind
        [[nodiscard]] bool Start(uint32_t maxTextureSide);
        /// Deletes every texture ImGui had made and every object. Safe to call when not started
        void Stop();

        [[nodiscard]] bool IsStarted() const {
            return _program != 0;
        }

        /// Draws @p drawData into @p framebuffer, whose colour is sRGB and whose row 0 is the top of the picture. It leaves its own GL state
        /// behind: the caller's next draw sets up its own
        void Render(ImDrawData& drawData, uint32_t framebuffer);

    private:
        void UpdateTexture(ImTextureData& texture);
        // Everything a draw of ImGui reads but its geometry, texture and scissor
        void SetUpState(const ImDrawData& drawData, uint32_t framebuffer, int width, int height) const;

        uint32_t _program = 0;
        uint32_t _vertexArray = 0;
        uint32_t _constants = 0;
        WebGlFrameGeometry _geometry;
    };

}  // namespace BECore
