#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// The most texture slots a shader declares
    constexpr uint32_t kMaxShaderTextureSlots = 8;
    static_assert(kMaxShaderTextureSlots <= kMaxTextureSlots, "a shader declares no slot the interface of the device lacks");

    /// The most of them that are `BAGI_TEXTURE`: the last slot is left to a `BAGI_SCREEN_TEXTURE` alone, since a backend may bind every numbered
    /// one apart (the Vulkan backend: a descriptor set each)
    constexpr uint32_t kMaxNumberedTextureSlots = kMaxShaderTextureSlots - 1;

    /// What a shader declares, whatever backend compiled it: what a PipelineDesc has to match, and what a backend needs to know of the code it
    /// takes. Read from the shader's reflection (`Renderer/Shader/CLAUDE.md`, "The interface"), never written by hand
    struct ShaderInterface {
        uint32_t frameConstantsSize = 0;       ///< bytes of ConstantsSlot::Frame, 0 for none
        uint32_t drawConstantsSize = 0;        ///< bytes of ConstantsSlot::Draw, 0 for none
        Span<const uint32_t> vertexLocations;  ///< the vertex inputs the shader reads
        uint32_t textureSlots = 0;             ///< textures the fragment stage reads, in slots from 0 without a gap
        bool screenTexture = false;            ///< the last of them is a `BAGI_SCREEN_TEXTURE`
        /// false: a shader of a depth-only pipeline, and of no other. A depth-only pipeline may have a fragment stage too, which writes no
        /// colour and decides what reaches the depth (an alpha test)
        bool fragmentStage = true;
        uint32_t storageStride = 0;  ///< bytes of an element of the storage block the vertex stage reads, 0 for none

        /// The slots below the screen texture's
        [[nodiscard]] constexpr uint32_t NumberedTextureSlots() const {
            return textureSlots - (screenTexture ? 1 : 0);
        }
    };

    /// The interface of the shader @p id of `CoreManager::GetShaderLibrary()`, compiling it on its first use, or nothing when no layer has a shader of
    /// that name or it does not compile. By value: `vertexLocations` points into the library, so the interface is valid until the library is
    /// cleared or refreshed
    [[nodiscard]] Optional<ShaderInterface> FindShaderInterface(ShaderId id);

}  // namespace BECore
