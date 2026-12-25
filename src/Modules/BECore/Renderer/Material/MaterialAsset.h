#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/BlendMode.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/TextureSampling.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /// The whole suffix of a material file: what picks its loader and its kind of asset
    inline constexpr StringView kMaterialFileSuffix = ".material.xml";

    /// One `<item>` of a material's `<parameters>`: a value for the shader's parameter of that name, as many of `x y z w` as it has components
    struct MaterialParameter {
        BE_CLASS(MaterialParameter)

        BE_REFLECT_FIELD PoolString name;
        BE_REFLECT_FIELD float x = 0.0f;
        BE_REFLECT_FIELD float y = 0.0f;
        BE_REFLECT_FIELD float z = 0.0f;
        /// Not written is 1, so a colour without its alpha is opaque
        BE_REFLECT_FIELD float w = 1.0f;

        [[nodiscard]] bool operator==(const MaterialParameter&) const = default;
    };

    /// One `<item>` of a material's `<textures>`: the picture of the shader's texture of that name
    struct MaterialTexture {
        BE_CLASS(MaterialTexture)

        BE_REFLECT_FIELD PoolString name;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(asset(Texture)) PoolString texturePath;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(drawer(sprite)) PoolString spriteId;  ///< of the TextureLibrary, wins over `texturePath`
        /// How a mesh reads `texturePath` past UV 0 to 1; not read with a `spriteId`, which a repeat would tile with its whole atlas
        BE_REFLECT_FIELD TextureWrap wrapU = TextureWrap::Clamp;
        BE_REFLECT_FIELD TextureWrap wrapV = TextureWrap::Clamp;

        [[nodiscard]] bool operator==(const MaterialTexture&) const = default;
    };

    /**
     * @brief What a `*.material.xml` file says: a shader, the state it draws with and the values of its parameters and textures
     *
     * The file is read strictly (`ReadMaterialAsset`); `Renderer/Material/CLAUDE.md` has an example and the rules of the values.
     */
    struct MaterialAsset {
        BE_CLASS(MaterialAsset)

        /// A shader of the ShaderLibrary, empty for the engine's lit surface
        BE_REFLECT_FIELD PoolString shader;
        BE_REFLECT_FIELD CullMode cull = CullMode::Back;
        BE_REFLECT_FIELD BlendMode blend = BlendMode::Alpha;
        BE_REFLECT_FIELD bool depthTest = true;
        BE_REFLECT_FIELD bool depthWrite = true;
        BE_REFLECT_FIELD Vector<MaterialParameter> parameters;
        BE_REFLECT_FIELD Vector<MaterialTexture> textures;

        [[nodiscard]] bool operator==(const MaterialAsset&) const = default;
    };

    /**
     * @brief Reads the text of a `.material.xml` file
     *
     * The root element is `Material`. An unknown key, a repeated element, a malformed value, an item without a name, a name listed twice and a
     * texture that names no picture are errors: the result is the asset, or all the findings, each with the line of the text. Whether the shader
     * has the names is not checked here (`PackMaterial` says).
     */
    [[nodiscard]] std::expected<MaterialAsset, Vector<String>> ReadMaterialAsset(StringView xmlText);

}  // namespace BECore
