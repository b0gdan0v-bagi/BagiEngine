#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Render3D/ShaderInterface.h>
#include <BECore/Renderer/Shader/ShaderForms.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// Texels of a row of the RGBA32F texture the vertex stage reads where the other backends read a storage buffer (Skinning.slangh)
    constexpr uint32_t kWebGlStorageRowTexels = ShaderFormArguments::kWebGlStorageRowTexels;
    /// The texture unit of that texture, above the units of the texture slots, so a draw's textures never take its place
    constexpr uint32_t kWebGlStorageUnit = kMaxTextureSlots;

    /// The GLSL ES 3.00 text of both stages of a program. The text has no terminator: GL gets the length
    struct WebGlShaderSources {
        StringView vertex;
        StringView fragment;
    };

    struct WebGlShader {
        ShaderInterface declared;
        WebGlShaderSources sources;       ///< the fragment text of `EmptyFragment` where the shader declares no fragment stage: GL links no program without one
        Span<const String> textureNames;  ///< the name of each texture slot; the view lives as long as the sources
    };

    /// The shader @p id of the library's `GlslEs` blobs (`FindGlslEsProgram`). Nothing when no layer has it or no cook made its `GlslEs` form; the
    /// views live as long as the library keeps the shader
    [[nodiscard]] Optional<WebGlShader> FindWebGlShader(ShaderId id);

    /// The program that draws ImGui's draw data (no pipeline of the device is made of it): the shader `ImGui` of the library
    [[nodiscard]] Optional<WebGlShaderSources> GetWebGlImGuiShaderSources();

}  // namespace BECore
