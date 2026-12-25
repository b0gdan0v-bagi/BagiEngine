#pragma once

#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Renderer/Material/MaterialAsset.h>
#include <BECore/Renderer/Shader/ShaderReflection.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// The parameters and textures of the engine's lit surface, what a material with no shader may set
    inline constexpr StringView kTintParameter = "tint";
    inline constexpr StringView kNormalScaleParameter = "normalScale";
    inline constexpr StringView kAlphaCutoffParameter = "alphaCutoff";
    /// What a material says of its surface, drawn by the instanced lit shaders (metallic and roughness 0 to 1, the emissive colour linear, as
    /// glTF has them)
    inline constexpr StringView kMetallicFactorParameter = "metallicFactor";
    inline constexpr StringView kRoughnessFactorParameter = "roughnessFactor";
    inline constexpr StringView kEmissiveFactorParameter = "emissiveFactor";
    /// How far the occlusion map dims the ambient light, 0 to 1
    inline constexpr StringView kOcclusionStrengthParameter = "occlusionStrength";
    /// The share of the sun that passes through the surface, 0 to 1
    inline constexpr StringView kTranslucencyParameter = "translucency";

    /// The textures of the lit surface, under the names a material's own shader asks for them by too
    struct SurfaceTextureNames {
        static constexpr auto baseColor = "baseColor"_intern;
        static constexpr auto normalMap = "normalMap"_intern;
        static constexpr auto metallicRoughnessMap = "metallicRoughnessMap"_intern;
        static constexpr auto occlusionMap = "occlusionMap"_intern;
        static constexpr auto emissiveMap = "emissiveMap"_intern;
    };

    /// A material as one shader takes it
    struct PackedMaterial {
        /// The Draw block: the values of the parameters at their offsets, the rest zero; the first `constantsSize` bytes are the block
        alignas(kConstantsAlignment) Array<uint8_t, kMaxDrawConstantsBytes> constants{};
        uint32_t constantsSize = 0;
        /// By slot; a slot the asset gives no picture has an empty name
        Array<MaterialTexture, kMaxShaderTextureSlots> textures{};
        /// The names of the asset that the shader does not have; the asset keeps them, so another shader does not lose their values
        Vector<String> findings;
    };

    /// Writes @p values, as a file writes them (a colour as sRGB), into the block of @p packed where @p parameter lies
    void WriteParameter(const ShaderParameter& parameter, Array<float, 4> values, PackedMaterial& packed);

    /// The values of @p parameter as the block of @p packed holds them (a colour linear); the components the parameter lacks are zero
    [[nodiscard]] Array<float, 4> ReadParameter(const ShaderParameter& parameter, const PackedMaterial& packed);

    /**
     * @brief The values of @p asset laid out for @p shader
     *
     * A parameter the asset does not set takes the shader's default, else zero. A colour (the default too) is sRGB as written and linear as
     * packed, its alpha as written. Allocates nothing when there are no findings.
     */
    [[nodiscard]] PackedMaterial PackMaterial(const MaterialAsset& asset, const ShaderReflection& shader);

    /// The interface of the lit surface as a material sees it, for `PackMaterial` of an asset with no shader: `tint` (a colour, white),
    /// `normalScale` (1), `alphaCutoff` (0), `metallicFactor` (0), `roughnessFactor` (1), `emissiveFactor` (black), `occlusionStrength` (1),
    /// `translucency` (0) and the textures `baseColor`, `normalMap`, `metallicRoughnessMap`, `occlusionMap` and `emissiveMap`. No shader has this block:
    /// its values are read back by the offsets of `parameters`
    [[nodiscard]] const ShaderReflection& LitSurfaceReflection();

}  // namespace BECore
