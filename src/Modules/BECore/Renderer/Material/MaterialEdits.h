#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Material/MaterialAsset.h>
#include <BECore/Renderer/Shader/ShaderReflection.h>
#include <BECore/Types/Types.h>
#include <expected>

/**
 * @brief Edits of a material as data, against the interface of its shader (`.claude/rules/control-document-api.md`, "Materials")
 *
 * Every function takes @p shader as the interface of the asset's shader, the lit surface's for an empty one, and null for a shader that has none:
 * the names the asset lists then stay editable. The shadow map is the renderer's and no texture of a material. Paths are client text: compared with
 * the names of the shader and the asset, never interned before one matched.
 */
namespace BECore::MaterialEdits {

    /// A parameter of a material: one of the shader, of the asset or of both
    struct ParameterRow {
        MaterialParameter values;  ///< the name and what it is drawn with, in the units of the file
        uint32_t components = 4;   ///< all of them for a name the shader does not have
        bool color = false;
        bool set = false;      ///< the asset lists it
        bool unknown = false;  ///< the shader does not have it
    };

    /// A texture of a material, as ParameterRow; one the asset does not list has no source
    struct TextureRow {
        MaterialTexture item;
        bool set = false;
        bool unknown = false;
    };

    /// The parameters of @p shader in its order, then the names the asset lists besides
    [[nodiscard]] Vector<ParameterRow> ListParameters(const MaterialAsset& asset, const ShaderReflection* shader);

    /// The textures, as ListParameters(), without the shadow map
    [[nodiscard]] Vector<TextureRow> ListTextures(const MaterialAsset& asset, const ShaderReflection* shader);

    /// Puts @p item in the place of the item of its name, or adds it
    void PutItem(MaterialAsset& asset, const MaterialParameter& item);

    /// As for a parameter, but a texture item with no source is taken out instead, since a reader refuses it
    void PutItem(MaterialAsset& asset, const MaterialTexture& item);

    /// Takes the item of the parameter @p name out, back to the default; nothing without one
    void RemoveParameter(MaterialAsset& asset, PoolString name);

    void RemoveTexture(MaterialAsset& asset, PoolString name);

    /// The value at @p path, in the units of the file
    [[nodiscard]] std::expected<PropertyValue, ControlError> Get(const MaterialAsset& asset, const ShaderReflection* shader, StringView path);

    /**
     * @brief Writes the value at @p path; a refused write changes nothing
     *
     * A name the shader has and the asset does not list gets its item. `""` to `parameters.<name>` takes the item out, and a texture item left with no
     * source goes, since a reader refuses it. @p shaderNames are the values `shader` takes besides `""`.
     */
    [[nodiscard]] std::expected<void, ControlError> Set(MaterialAsset& asset, const ShaderReflection* shader, Span<const ShaderId> shaderNames, StringView path, const PropertyValue& value);

    /**
     * @brief Replaces what @p path names by @p value, all or nothing: a refused put changes nothing
     *
     * `parameters.<name>` takes a number (a one-component parameter), an object of its components (`x y z w` or `r g b a`) or `null`; `textures.<name>` an object
     * `{texturePath?, spriteId?, wrapU?, wrapV?}` or `null`. What an item does not name goes back to the shader's default, and `null` takes the item out. `parameters` and
     * `textures` take an object of such items, the items it does not name are taken out. Every name and value is judged as Set() judges it. Any other
     * path is a leaf: a scalar value is Set(), any other value is `type_mismatch`.
     */
    [[nodiscard]] std::expected<void, ControlError> Put(MaterialAsset& asset, const ShaderReflection* shader, Span<const ShaderId> shaderNames, StringView path, JsonView value);

    /**
     * @brief Writes what @p path names as one JSON value, the whole material with the interface of its shader for an empty one
     *
     * @p shaderError says why @p shader is null, and is in the whole material then. Nothing is written on an error.
     */
    [[nodiscard]] std::expected<void, ControlError> WriteSnapshot(const MaterialAsset& asset, const ShaderReflection* shader, StringView shaderError, StringView path, JsonWriter& writer);

    /// @p loaded, the asset of a file that changed, with what @p current has changed against @p base: field by field, item by item by name
    [[nodiscard]] MaterialAsset Merge(const MaterialAsset& loaded, const MaterialAsset& current, const MaterialAsset& base);

    /// Orders both lists by name: two assets that differ only in the order of their items are then equal
    void SortItems(MaterialAsset& asset);

}  // namespace BECore::MaterialEdits
