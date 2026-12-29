#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /// One `<item>` of a descriptor's `<parameters>`: what the reflection cannot say about a field of the Draw block
    struct ShaderParameterDescriptor {
        BE_CLASS(ShaderParameterDescriptor)

        BE_REFLECT_FIELD String name;
        /// The value of a material that sets none, as many as the field has components
        BE_REFLECT_FIELD float x = 0.0f;
        BE_REFLECT_FIELD float y = 0.0f;
        BE_REFLECT_FIELD float z = 0.0f;
        /// Not written is 1, so a colour without its alpha is opaque
        BE_REFLECT_FIELD float w = 1.0f;
        /// A `float3` or `float4` colour, written as sRGB
        BE_REFLECT_FIELD bool color = false;
    };

    /**
     * @brief What a `config/shaders/<Name>.shader` file says: the source and entry points of one shader, and the macros of its variant
     *
     * The shader's name is the file's stem, not a field. One source serves many shaders, one descriptor each (`Lit3DShadowedInstanced` is `Lit3D.slang`
     * with `SHADOWED`). The file is read strictly (`ReadShaderDescriptor`); `Shader/CLAUDE.md` has an example.
     */
    struct ShaderDescriptor {
        BE_CLASS(ShaderDescriptor)

        /// The file name of the `.slang` source in `config/shaders/`, no folder
        BE_REFLECT_FIELD String source;
        BE_REFLECT_FIELD String vertexEntry;
        /// Empty for a shader that has no fragment stage (depth only)
        BE_REFLECT_FIELD String fragmentEntry;
        /// `NAME` or `NAME=value`, for every form
        BE_REFLECT_FIELD Vector<String> defines;
        /// Added for the GLSL ES form only: what the skinned shaders need in place of a storage buffer
        BE_REFLECT_FIELD Vector<String> webGlDefines;
        /// Defaults and colour marks of fields of the Draw block; a name that is no such field fails the compile
        BE_REFLECT_FIELD Vector<ShaderParameterDescriptor> parameters;

        [[nodiscard]] bool HasFragmentStage() const {
            return !fragmentEntry.empty();
        }
    };

    /// What is wrong with @p descriptor, one sentence each; empty when it is usable. The compile calls it too, so a descriptor built in code is held to the file's rules
    [[nodiscard]] Vector<String> FindShaderDescriptorFindings(const ShaderDescriptor& descriptor);

    /**
     * @brief Reads the text of a `.shader` file
     *
     * The root element is `Shader`. An unknown key, a repeated element, a malformed value and every finding of `FindShaderDescriptorFindings` is
     * an error, as in the cook of a config: the result is the descriptor, or all the findings (`<path>: <message>`, with the line of the text).
     */
    [[nodiscard]] std::expected<ShaderDescriptor, Vector<String>> ReadShaderDescriptor(StringView xmlText);

}  // namespace BECore
