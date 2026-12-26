#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// The code a backend takes for one shader, one blob per form and stage (`Shader/CLAUDE.md`, "The forms")
    CORE_ENUM(ShaderForm, uint8_t,
              VulkanSpirv,  ///< SPIR-V 1.3 in the default binding layout, the engine's Vulkan backend
              SdlSpirv,     ///< SPIR-V 1.0 in the binding layout SDL's GPU API fixes per stage
              Metal,        ///< Metal source, one per entry point, which keeps its name
              GlslEs,       ///< GLSL ES 3.00 for WebGL 2 and OpenGL ES 3.0, translated from SPIR-V
              Wgsl          ///< WGSL for WebGPU, one module per entry point, which keeps its name
    )

    CORE_ENUM(ShaderStage, uint8_t, Vertex, Fragment)

    inline constexpr size_t kShaderFormCount = EnumUtils<ShaderForm>::Count();
    inline constexpr size_t kShaderStageCount = EnumUtils<ShaderStage>::Count();

    /// Every form, in the order of the enum: what a cook makes and a verify expects
    inline constexpr Array<ShaderForm, kShaderFormCount> kAllShaderForms{ShaderForm::VulkanSpirv, ShaderForm::SdlSpirv, ShaderForm::Metal, ShaderForm::GlslEs, ShaderForm::Wgsl};

    /// The tools' arguments of each form: the one place that says how a shader becomes a blob of a backend.
    namespace ShaderFormArguments {

        inline constexpr StringView kVulkanSpirvProfile = "spirv_1_3";

        /// The profile of SDL's SPIR-V and of the SPIR-V that spirv-cross reads
        inline constexpr StringView kSpirv10Profile = "spirv_1_0";

        /// slangc calls SPIR-V 1.0 too old; it is the version SDL's Vulkan instance takes, so the warning is silenced
        inline constexpr StringView kSpirv10Warning = "50011";

        /// The macros of `config/shaders/ShaderBindings.slangh`: the binding layout of a stage of SDL's GPU API, the Draw block as a uniform buffer
        /// for a translation that cannot take a push constant, and the binding layout of WebGPU
        inline constexpr StringView kSdlVertexDefine = "BAGI_SDL_VERTEX";
        inline constexpr StringView kSdlFragmentDefine = "BAGI_SDL_FRAGMENT";
        inline constexpr StringView kUniformDrawDefine = "BAGI_UNIFORM_DRAW";
        inline constexpr StringView kWgslDefine = "BAGI_WGSL";

        inline constexpr StringView kGlslEsVersion = "300";

        /// How many interface variables of each side spirv-cross renames to `bagiVarying<n>`, by location. ES 3.00 matches what one stage hands
        /// the next by name, which slangc derives from the stage, so both sides are renamed
        inline constexpr uint32_t kGlslEsVaryingCount = 16;
        inline constexpr StringView kGlslEsVaryingPrefix = "bagiVarying";

        /// The texels of a row of the texture that stands in for the storage buffer in the GLSL ES form. A descriptor's `webGlDefines` names it as
        /// `BAGI_STORAGE_ROW_TEXELS=<n>`, and it is the width of the texture the WebGL device fills: the one place for both
        inline constexpr uint32_t kWebGlStorageRowTexels = 1024;

    }  // namespace ShaderFormArguments

}  // namespace BECore
