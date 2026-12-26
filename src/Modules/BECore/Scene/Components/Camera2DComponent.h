#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/ViewTransform.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class SceneCamera2DSystem;

    /**
     * @brief Moves and magnifies the 2D picture of a scene: the place of its node is the scene point shown at the center of the view
     *        (`Scene/CLAUDE.md`, "2D camera").
     */
    class Camera2DComponent : public IComponent {
        BE_CLASS(Camera2DComponent, ICON = camera, CATEGORY = render)
    public:
        static constexpr float kMinZoom = 0.01f;
        static constexpr float kMaxZoom = 100.0f;

        Camera2DComponent() = default;
        ~Camera2DComponent() override = default;

        bool HasOnDraw() const override {
            return false;
        }
        bool KeepsPlaceOnOriginShift() const override {
            return true;
        }
        void OnAttached() override;
        void OnDetached() override;

        /// The map from scene units to view units for a view of @p viewSize; empty without a transform or with a place that is not finite
        BE_CPP_ONLY("engine: SceneCamera2DSystem") [[nodiscard]] Optional<ViewTransform> MakeViewTransform(Vec2 viewSize) const;

        /// Above 1 magnifies. A value that is not finite or not above 0 counts as 1, else it is held within kMinZoom and kMaxZoom
        BE_REFLECT_FIELD float _zoom = 1.0f;

    private:
        SceneCamera2DSystem* _system = nullptr;  // set while registered
    };

}  // namespace BECore
