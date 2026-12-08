#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Render3D/ShaderInterface.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// Texels of a row of the RGBA32F texture the vertex stage reads where the other backends read a storage buffer (Skinning.slangh)
    constexpr uint32_t kWebGlStorageRowTexels = BAGI_STORAGE_ROW_TEXELS;
    /// The texture unit of that texture, above the units of the texture slots, so a draw's textures never take its place
    constexpr uint32_t kWebGlStorageUnit = kMaxTextureSlots;

    /// The GLSL ES 3.00 source of both stages of a program, each closed by a zero
    struct WebGlShaderSources {
        const char* vertex = "";
        const char* fragment = "";
    };

    struct WebGlShader {
        const ShaderInterface* declared = nullptr;
        WebGlShaderSources sources;  ///< an empty fragment stage where the shader declares none: GL links no program without one
    };

    /// The shader @p id of the build. Nothing when the build has no shader of that name
    [[nodiscard]] Optional<WebGlShader> FindWebGlShader(ShaderId id);

    /// The program that draws ImGui's draw data (no ShaderId: no pipeline of the device is made of it)
    [[nodiscard]] WebGlShaderSources GetWebGlImGuiShaderSources();

}  // namespace BECore
