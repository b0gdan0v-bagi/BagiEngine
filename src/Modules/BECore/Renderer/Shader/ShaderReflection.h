#pragma once

#include <BECore/Renderer/Render3D/ShaderInterface.h>
#include <BECore/Renderer/Shader/ShaderCompile.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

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
        bool fragmentStage = true;
        uint32_t storageStride = 0;

        /// A view that borrows `vertexLocations`: it ends with this object or with the next change to it
        [[nodiscard]] ShaderInterface ToInterface() const {
            return ShaderInterface{
                .frameConstantsSize = frameConstantsSize,
                .drawConstantsSize = drawConstantsSize,
                .vertexLocations = {vertexLocations.data(), vertexLocations.size()},
                .textureSlots = textureSlots,
                .fragmentStage = fragmentStage,
                .storageStride = storageStride,
            };
        }

        [[nodiscard]] bool operator==(const ShaderReflection&) const = default;
    };

    /**
     * @brief The interface of a shader from the text of `slangc -reflection-json` of its vertex entry and, when it has one, its fragment entry
     *
     * The text is a tool's output, so a document that lacks what is read here, or says it in a shape that is not the engine's layout (a texture
     * outside `BAGI_TEXTURE`, a gap in the texture slots, more than `kMaxShaderTextureSlots`), is a refusal that names the key or the object.
     */
    [[nodiscard]] std::expected<ShaderReflection, String> ParseShaderReflection(StringView vertexJson, Optional<StringView> fragmentJson);

    /// Runs `slangc -reflection-json` for each entry of the `VulkanSpirv` compile of the request (the forms of the request are not read) and parses it
    [[nodiscard]] std::expected<ShaderReflection, String> ReflectShader(const ShaderCompileRequest& request);

}  // namespace BECore
