#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/Material/MaterialAsset.h>
#include <BECore/Renderer/Material/MaterialPacking.h>
#include <BECore/Renderer/Material/SurfacePicture.h>
#include <BECore/Renderer/Render3D/Material.h>
#include <BECore/Renderer/Shader/ShaderReflection.h>
#include <BECore/Resource/IResource.h>
#include <BECore/Types/Types.h>
#include <Events/SubscriptionHolder.h>
#include <cstdint>

namespace BECore {

    namespace RenderEvents {
        struct ShaderReplacedEvent;
    }

    /**
     * @brief A material ready to draw with: the file of a `.material.xml`, or one made in memory (`Renderer/Material/CLAUDE.md`, "The resource")
     *
     * Loading only reads and parses. `Prepare()`, at the first use by a drawer, asks the ShaderLibrary and loads the textures; it and everything
     * behind it is of the main thread. A prepared one follows the replacements of its shader, so its last reference goes on the main thread.
     */
    class MaterialResource : public IResource, public SubscriptionHolder {
        BE_CLASS(MaterialResource)
    public:
        MaterialResource() = default;
        ~MaterialResource() override = default;

        ResourceState GetState() const override;
        PoolString GetPath() const override;
        uint64_t GetMemoryUsage() const override;
        PoolString GetTypeName() const override;
        /// The files of the textures, which Prepare() loads
        void CollectAssets(Vector<PoolString>& assets) const override;

        /// A loaded material of @p asset that no file holds
        [[nodiscard]] static IntrusivePtr<MaterialResource> Create(PoolString path, MaterialAsset asset);

        /// Gives the texture of the name @p name as a ready picture, which nothing then loads, read on a mesh as @p wrap says; before Prepare()
        void SetTexture(PoolString name, IntrusivePtr<ITexture> texture, TextureWrapping wrap = {});

        /**
         * @brief Resolves the shader, packs the parameter block and loads the textures; a second call does nothing
         *
         * A shader no layer has or one that does not build leaves the material the lit surface with its textures, and is logged once.
         */
        void Prepare();

        /**
         * @brief Takes @p asset in place of the one it has, so every holder of this object draws it; main thread
         *
         * A `Failed` resource becomes `Loaded`. A prepared one is ready again when the call returns: its values are packed anew, which drops
         * what SetParameter() wrote, and the shader is resolved and the textures loaded again only when the shader or a texture of the asset
         * changed. An asset equal to the one there changes nothing.
         */
        void Reload(MaterialAsset asset);

        /**
         * @brief Makes @p material show this one: `asset` is set, and the fields of the lit surface are filled, preparing first
         *
         * The tint is multiplied into the one there, a texture already there stays with its wrap, and cull `None` is `doubleSided`. A map (normal, metallic-roughness,
         * occlusion, emissive) lying in another part of its texture than the colour is not set. A material that did not load leaves @p material as it is. @p material borrows this object.
         */
        void Apply(Material& material);

        /**
         * @brief Prepare(), then whether a sprite can be drawn with the material: its shader is there and fits the sprite pipeline description
         * (`Renderer/Material/CLAUDE.md`, "A sprite shader"); main thread
         *
         * Cheap enough for every draw: the answer is kept until the shader is another one. A material that cannot is one `LOG_WARNING`.
         */
        [[nodiscard]] bool PrepareForSprite();

        /// PrepareForSprite() with nothing said of a material that cannot: for a view that asks how to show one
        [[nodiscard]] bool FitsSprite();

        /// Changes what a parameter of the shader in use is drawn with, in the units of the file (a colour as sRGB); false when it has no such one.
        /// Every user of this resource sees it, and `GetAsset()` does not. It lasts over a replacement of the shader, not over a Reload()
        bool SetParameter(PoolString name, const Array<float, 4>& value);

        /// As read: `Failed` ones keep the default
        [[nodiscard]] const MaterialAsset& GetAsset() const {
            return _asset;
        }

        /// Whether it is drawn other than the lit surface: by a shader of its own, or in a state the surface pipelines do not have
        [[nodiscard]] bool HasOwnPipeline() const {
            return !_shader.Empty() || _asset.cull == CullMode::Front || !_asset.depthTest || KeepsListOrder();
        }

        /// Whether what it draws depends on what is behind it, so instances of it keep the order of the list: a blend that adds or multiplies, or no depth write
        [[nodiscard]] bool KeepsListOrder() const {
            return _asset.blend != BlendMode::Alpha || !_asset.depthWrite;
        }

        /// The shader in use, empty for the lit surface; after Prepare()
        [[nodiscard]] PoolString GetShader() const {
            return _shader;
        }

        /// The parameter block of the shader in use; after Prepare()
        [[nodiscard]] Span<const uint8_t> GetConstants() const {
            return {_packed.constants.data(), _packed.constantsSize};
        }

        /// The texture of the name @p name, null when the material sets none; after Prepare()
        [[nodiscard]] ITexture* FindTexture(PoolString name) const;
        /// The wrap modes a mesh reads that texture with, the default when the material sets none; after Prepare()
        [[nodiscard]] TextureWrapping FindWrapping(PoolString name) const;

    private:
        friend class MaterialLoader;

        /// A texture of the material by the name the shader has it by
        struct NamedPicture {
            PoolString name;
            SurfacePicture picture;
            TextureWrapping wrap;
            bool given = false;  ///< by SetTexture(): no asset loads it, so none replaces it
        };

        /// What Apply() takes, so that it searches and converts nothing
        struct PreparedSurface {
            /// Places in `_pictures`, read live: a texture reloaded in place shows at once
            Optional<size_t> baseColor;
            Optional<size_t> normalMap;
            Optional<size_t> metallicRoughnessMap;
            Optional<size_t> occlusionMap;
            Optional<size_t> emissiveMap;
            /// The values are those of the lit surface, not made for a shader of the material's own
            Color tint;
            float normalScale = 0.0f;
            float alphaCutoff = 0.0f;
            float metallic = 0.0f;
            float roughness = 0.0f;
            Vec3 emissive;
            float occlusionStrength = 0.0f;
            float translucency = 0.0f;
        };

        void SetLoaded(PoolString path, MaterialAsset asset);
        void SetFailed(PoolString path);

        /// The interface the parameter block is laid out by: the shader's, else that of the lit surface
        [[nodiscard]] const ShaderReflection& Interface() const;
        /// Null when the block has none of the name
        [[nodiscard]] const ShaderParameter* FindParameter(StringView name) const;
        /// Subscribes to the replacements of shaders once the asset names one
        void FollowShader();
        void OnShaderReplaced(const RenderEvents::ShaderReplacedEvent& event);
        void ResolveShader();
        /// Why no sprite can be drawn with the material, empty when one can; after Prepare()
        [[nodiscard]] String FindSpriteMisfit() const;
        /// Lays the values of the asset out for the shader in use; a finding the block before had already is not logged again
        void Pack();
        void LoadTextures();
        /// Lets go of the loaded pictures and loads those the block names now
        void ReloadTextures();
        /// Makes `_surface` anew; whatever changes the block or the pictures of a prepared material ends with it
        void RefreshSurface();
        [[nodiscard]] Optional<size_t> FindPicturePlace(PoolString name) const;
        /// Null when there is no @p place
        [[nodiscard]] const NamedPicture* PictureAt(Optional<size_t> place) const {
            return place ? &_pictures[*place] : nullptr;
        }
        /// The parameter @p name of the block, zeros when the shader has none
        [[nodiscard]] Array<float, 4> ReadValue(StringView name) const;

        /// What SetParameter() wrote, kept by name for the block of another shader
        struct WrittenValue {
            PoolString name;
            Array<float, 4> values{};
        };

        PoolString _path;
        MaterialAsset _asset;
        PoolString _shader;
        ShaderReflection _reflection;  ///< a copy: the library's moves with a refresh
        PackedMaterial _packed;
        Vector<NamedPicture> _pictures;
        Vector<WrittenValue> _written;
        PreparedSurface _surface;
        Optional<String> _spriteMisfit;  ///< of FindSpriteMisfit(); none until asked, and again once the shader is resolved
        ResourceState _state = ResourceState::Unloaded;
        bool _prepared = false;
        bool _followsShader = false;
        bool _isSpriteMisfitSaid = false;
    };

}  // namespace BECore
