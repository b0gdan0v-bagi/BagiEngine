#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Memory/Pooled.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Render3D/Material.h>
#include <BECore/Resource/ResourceHandle.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Spatial/SpatialMeshKey.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class SceneSpatialSystem;

    /// What one part of a mesh renderer looks like: the texture multiplied by the tint, the tint alone without a texture. With a material file
    /// the tint multiplies the material's, and a texture or a sprite named here replaces its `baseColor`
    struct MeshRendererMaterial {
        BE_CLASS(MeshRendererMaterial)

        BE_REFLECT_FIELD BE_FIELD_ATTRS(asset(Material)) PoolString materialPath;  ///< a `.material.xml`; empty: the lit surface of the fields below
        BE_REFLECT_FIELD Color tint{255, 255, 255, 255};
        BE_REFLECT_FIELD BE_FIELD_ATTRS(drawer(sprite)) PoolString spriteId;  ///< of the TextureLibrary, whose texture and source rect win over `texturePath`
        BE_REFLECT_FIELD BE_FIELD_ATTRS(asset(Texture)) PoolString texturePath;
    };

    /**
     * @brief A box, a rounded box, a plane or a sphere drawn in 3D at the node's world matrix (`Scene/Spatial/CLAUDE.md`)
     *
     * The geometry has the size of the fields, centered on the node's origin. The fields are read at every draw, but for the textures and material
     * files of the materials, which are loaded at the attach and on OnPropertyWritten().
     */
    class MeshRendererComponent : public IComponent {
        BE_CLASS(MeshRendererComponent, ICON = box, CATEGORY = render)
    public:
        BE_POOLED_SINGLE_THREAD(MeshRendererComponent)

        MeshRendererComponent() = default;
        ~MeshRendererComponent() override = default;

        bool HasOnDraw() const override {
            return false;
        }
        bool IsSpatial() const override {
            return true;
        }
        void OnAttached() override;
        void OnDetached() override;
        void CollectAssets(Vector<PoolString>& assets) const override;
        void OnPropertyWritten(StringView field) override;
        bool WantsInspectorWrites() const override {
            return true;
        }
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;

        BE_CPP_ONLY("engine: SceneSpatialSystem") [[nodiscard]] SpatialMeshKey GetMeshKey() const;

        /// Names this renderer in the MeshInstance::motionId of what it draws: no other one of its scene gets the value, also after this one is gone.
        /// Set at each attach; 0 before the first
        BE_CPP_ONLY("engine: SceneSpatialSystem") [[nodiscard]] uint32_t GetMotionOwner() const {
            return _motionOwner;
        }

        /// Loads the textures and material files of the materials again: for code that writes a sprite id, a texture path or a material path
        BE_CPP_ONLY("tools and tests: a reload after code wrote the materials") void ReloadTextures();

        /// What the renderer draws the body of a box, or a plane, with
        BE_CPP_ONLY("engine: SceneSpatialSystem") [[nodiscard]] Material MakeBodyMaterial() const;
        /// What the renderer draws the face of a box with. Like MakeBodyMaterial() it prepares a material file at its first use
        BE_CPP_ONLY("engine: SceneSpatialSystem") [[nodiscard]] Material MakeFaceMaterial() const;

        BE_REFLECT_FIELD MeshShape _shape = MeshShape::Box;
        BE_REFLECT_FIELD Vec3 _size{1.0f, 1.0f, 1.0f};                  ///< world units before the node's scale; a plane reads x and z, a sphere fills it
        BE_REFLECT_FIELD float _radius = 0.1f;                          ///< of the rounding of a RoundedBox
        BE_REFLECT_FIELD uint32_t _segments = 4;                        ///< of the rounding of a RoundedBox or of a Sphere, as MakeRoundedBox() counts them
        BE_REFLECT_FIELD MeshRendererMaterial _material;                ///< of a plane, and of a box but for its face when that has its own
        BE_REFLECT_FIELD Optional<MeshRendererMaterial> _faceMaterial;  ///< of the +Y side of a box; unset: `_material`
        BE_REFLECT_FIELD bool _receiveDecals = true;                    ///< MeshInstance::receiveDecals of what it draws

        /// What one part loaded, with the names it was loaded for. A component with a MeshRendererMaterial of its own draws it through these too
        struct LoadedPart {
            PoolString spriteId;
            PoolString texturePath;
            PoolString materialPath;
            ResourceHandle<ITexture> texture;
            Rect uvRect{0.0f, 0.0f, 1.0f, 1.0f};
            ResourceHandle<MaterialResource> material;
        };

        /// Appends the texture and the material file that Load() of @p material takes, for a CollectAssets()
        static void CollectMaterialAssets(const MeshRendererMaterial& material, Vector<PoolString>& assets);
        /// Loads what @p loaded does not hold already, so a failure is logged once, under @p owner, and not at every write of another field
        static void Load(const MeshRendererMaterial& material, LoadedPart& loaded, StringView owner);
        /// @p loaded is what Load() filled from @p material. Prepares a material file at its first use
        static Material MakeMaterial(const MeshRendererMaterial& material, const LoadedPart& loaded);

    private:
        void LoadChanged();

        LoadedPart _body;
        LoadedPart _face;
        SceneSpatialSystem* _system = nullptr;  // set while registered
        uint32_t _motionOwner = 0;
    };

}  // namespace BECore
