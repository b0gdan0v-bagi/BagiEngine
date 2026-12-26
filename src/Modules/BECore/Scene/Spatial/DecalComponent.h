#pragma once

#include <BECore/Math/Angles.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Memory/Pooled.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/Render3D/Decal.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Spatial/MeshRendererComponent.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class SceneSpatialSystem;

    /**
     * @brief A box about the node that lays its material onto what takes decals inside it (`Scene/Spatial/CLAUDE.md`, "Decals")
     *
     * The box has the size of `_size` under the node's world matrix, and the picture is projected along its -Y (`Decal`). The fields are read at
     * every draw, but for the textures and the material file of `_material`, which are loaded at the attach and on OnPropertyWritten().
     */
    class DecalComponent : public IComponent {
        BE_CLASS(DecalComponent, ICON = sticker, CATEGORY = render)
    public:
        BE_POOLED_SINGLE_THREAD(DecalComponent)

        DecalComponent() = default;
        ~DecalComponent() override = default;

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

        /// Loads the textures and the material file of `_material` again: for code that writes a sprite id, a texture path or a material path
        BE_CPP_ONLY("tools and tests: a reload after code wrote the material") void ReloadTextures();

        /// The decal at the node's world matrix; empty for a size that draws nothing. Needs a node. It prepares a material file at its first use
        BE_CPP_ONLY("engine: SceneSpatialSystem") [[nodiscard]] Optional<Decal> MakeDecal() const;

        BE_REFLECT_FIELD Vec3 _size{1.0f, 0.5f, 1.0f};  ///< world units before the node's scale: x by z is the picture, y the depth it reaches
        BE_REFLECT_FIELD MeshRendererMaterial _material;
        BE_REFLECT_FIELD int32_t _order = 0;  ///< a decal of a higher one lies on top
        /// Degrees between the surface normal and the box's +Y: whole up to the start, gone from the end on
        BE_REFLECT_FIELD float _angleFadeStart = kDefaultDecalAngleFadeStart / kDegreesToRadians;
        BE_REFLECT_FIELD float _angleFadeEnd = kDefaultDecalAngleFadeEnd / kDegreesToRadians;
        BE_REFLECT_FIELD float _drawDistance = 0.0f;                 ///< metres from the camera beyond which it is not drawn; 0: no limit
        BE_REFLECT_FIELD float _fadeRange = kDefaultDecalFadeRange;  ///< metres before `_drawDistance` over which it goes; 0: at once

    private:
        void LoadMaterial();

        MeshRendererComponent::LoadedPart _surface;  // of `_material`
        SceneSpatialSystem* _system = nullptr;       // set while registered
    };

}  // namespace BECore
