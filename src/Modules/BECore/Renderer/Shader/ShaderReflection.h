#pragma once

#include <BECore/Renderer/Render3D/ShaderInterface.h>
#include <BECore/Renderer/Shader/ShaderCompile.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The most parameters a Draw block gives: each takes at least four of its bytes
    inline constexpr size_t kMaxShaderParameters = kMaxDrawConstantsBytes / sizeof(float);

    /// The longest name of a parameter or a texture of a shader
    inline constexpr size_t kMaxShaderMemberNameBytes = 128;

    /// A `float`, `float2`, `float3` or `float4` field of the Draw block: a value a material sets
    struct ShaderParameter {
        String name;
        uint32_t offset = 0;             ///< bytes into the Draw block, the same in every form
        uint32_t components = 1;         ///< 1 to 4
        Array<float, 4> defaultValue{};  ///< what the descriptor gives, else zero; the first `components` are read
        bool color = false;              ///< a colour: its values (the default too) are written as sRGB and packed linear, alpha apart

        [[nodiscard]] bool operator==(const ShaderParameter&) const = default;
    };

    /**
     * @brief What a shader declares, read from the compiler's reflection of its code (never written by hand): the owning form of `ShaderInterface`
     *
     * The fields mean what those of `ShaderInterface` mean. They are read from the `VulkanSpirv` compile, whose default binding layout is the one
     * the engine's slots are named in (`Shader/CLAUDE.md`, "The interface").
     */
    struct ShaderReflection {
        uint32_t frameConstantsSize = 0;
        uint32_t drawConstantsSize = 0;
        Vector<uint32_t> vertexLocations;
        uint32_t textureSlots = 0;
        bool screenTexture = false;
        bool fragmentStage = true;
        uint32_t storageStride = 0;
        Vector<ShaderParameter> parameters;  ///< in the order of the block
        Vector<String> textureNames;         ///< the name of each texture slot, `textureSlots` of them

        /// A view that borrows `vertexLocations`: it ends with this object or with the next change to it
        [[nodiscard]] ShaderInterface ToInterface() const {
            return ShaderInterface{
                .frameConstantsSize = frameConstantsSize,
                .drawConstantsSize = drawConstantsSize,
                .vertexLocations = {vertexLocations.data(), vertexLocations.size()},
                .textureSlots = textureSlots,
                .screenTexture = screenTexture,
                .fragmentStage = fragmentStage,
                .storageStride = storageStride,
            };
        }

        [[nodiscard]] bool operator==(const ShaderReflection&) const = default;
    };

    /**
     * @brief Gives the parameters of @p reflection the default values and colour marks of the descriptor's `<parameters>`
     *
     * A name that is no parameter of the Draw block, or a colour mark on fewer than three components, is a refusal that names it.
     */
    [[nodiscard]] std::expected<void, String> ApplyShaderParameters(Span<const ShaderParameterDescriptor> declared, ShaderReflection& reflection);

    /**
     * @brief The interface of a shader from the text of `slangc -reflection-json` of its vertex entry and, when it has one, its fragment entry
     *
     * The text is a tool's output, so a document that lacks what is read here, or says it in a shape that is not the engine's layout (a texture
     * outside `BAGI_TEXTURE` and `BAGI_SCREEN_TEXTURE`, a gap in the texture slots, more than `kMaxNumberedTextureSlots` of the first or one of the
     * second, a Draw block over `kMaxDrawConstantsBytes` or with a float field the forms lay out differently), is a refusal that names the key or
     * the object. `drawConstantsSize` is rounded up to `kConstantsAlignment`. The screen texture takes the slot after the last numbered one.
     */
    [[nodiscard]] std::expected<ShaderReflection, String> ParseShaderReflection(StringView vertexJson, Optional<StringView> fragmentJson);

    /// Runs `slangc -reflection-json` for each entry of the `VulkanSpirv` compile of the request (the forms of the request are not read), parses it and applies the descriptor's parameters
    [[nodiscard]] std::expected<ShaderReflection, String> ReflectShader(const ShaderCompileRequest& request);

}  // namespace BECore
