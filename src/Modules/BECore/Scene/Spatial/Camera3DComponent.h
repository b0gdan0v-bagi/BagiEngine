#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/Render3D/Camera3D.h>
#include <BECore/Renderer/Render3D/PostSettings.h>
#include <BECore/Scene/IComponent.h>
#include <numbers>

namespace BECore {

    class SceneSpatialSystem;

    /// The eye of the 3D pass of a scene, placed and turned by its node (`Scene/Spatial/CLAUDE.md`)
    class Camera3DComponent : public IComponent {
        BE_CLASS(Camera3DComponent, ICON = camera, CATEGORY = render)
    public:
        Camera3DComponent() = default;
        ~Camera3DComponent() override = default;

        bool HasOnDraw() const override {
            return false;
        }
        bool IsSpatial() const override {
            return true;
        }
        void OnAttached() override;
        void OnDetached() override;

        /// At the node's place in the world, looking along its -Z with its +Y up. Needs a node
        [[nodiscard]] Camera3D MakeCamera() const;

        /// What follows the 3D pass of this camera (`Scene3D::post`)
        [[nodiscard]] PostSettings MakePostSettings() const {
            return PostSettings{_tonemap, _exposure};
        }

        static constexpr float kRadiansPerDegree = std::numbers::pi_v<float> / 180.0f;

        BE_REFLECT_FIELD float _fovYDegrees = Camera3D::kDefaultFovYRadians / kRadiansPerDegree;  ///< full vertical angle, between 0 and 180
        BE_REFLECT_FIELD float _nearPlane = Camera3D::kDefaultNearPlane;                          ///< above 0
        BE_REFLECT_FIELD float _farPlane = Camera3D::kDefaultFarPlane;                            ///< above the near plane

        /// The curve of the HDR target; `None` draws the pass straight into the output, as before the field existed
        BE_REFLECT_FIELD Tonemap _tonemap = Tonemap::None;
        /// A factor of the linear colour before the tonemap, above 0 (a camera without a tonemap does not read it)
        BE_REFLECT_FIELD float _exposure = 1.0f;

    private:
        SceneSpatialSystem* _system = nullptr;  // set while registered
    };

}  // namespace BECore
