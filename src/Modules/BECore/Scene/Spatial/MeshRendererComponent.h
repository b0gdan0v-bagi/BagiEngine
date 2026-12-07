#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Memory/Pooled.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Spatial/SpatialMeshKey.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class SceneSpatialSystem;

    /// What one part of a mesh renderer looks like
    struct MeshRendererMaterial {
        BE_CLASS(MeshRendererMaterial)

        BE_REFLECT_FIELD Color tint{255, 255, 255, 255};
    };

    /**
     * @brief A box, a rounded box or a plane drawn in 3D at the node's world matrix (`Scene/Spatial/CLAUDE.md`)
     *
     * The geometry has the size of the fields, centered on the node's origin. The fields are read at every draw.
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

        [[nodiscard]] SpatialMeshKey GetMeshKey() const;

        BE_REFLECT_FIELD MeshShape _shape = MeshShape::Box;
        BE_REFLECT_FIELD Vec3 _size{1.0f, 1.0f, 1.0f};                  ///< world units before the node's scale; a plane reads x and z
        BE_REFLECT_FIELD float _radius = 0.1f;                          ///< of the rounding of a RoundedBox
        BE_REFLECT_FIELD uint32_t _segments = 4;                        ///< of the rounding of a RoundedBox, as MakeRoundedBox() counts them
        BE_REFLECT_FIELD MeshRendererMaterial _material;                ///< of a plane, and of a box but for its face when that has its own
        BE_REFLECT_FIELD Optional<MeshRendererMaterial> _faceMaterial;  ///< of the +Y side of a box; unset: `_material`

    private:
        SceneSpatialSystem* _system = nullptr;  // set while registered
    };

}  // namespace BECore
