#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>

namespace BECore {

    namespace SceneEvents {
        struct SceneUpdateEvent;
    }  // namespace SceneEvents

}  // namespace BECore

namespace BECore::Demo {

    /**
     * @brief Circles a point at a fixed radius and height and looks at it: the camera of the showcase scene.
     *
     * The angle is the start angle plus the speed times the game time since the component's first update with a transform, so the pose does not depend
     * on the frame rate, a pause holds it and the same frames give the same poses. Angle 0 stands on +Z and looks along -Z, as the cameras of the other
     * 3D scenes do; a positive speed carries it towards +X. Every frame writes the whole position and rotation of the node's TransformComponent (no
     * delta rule: nothing else is meant to move the node), and a node with no transform is left alone.
     *
     * Not stopped by the Animate toggle: the showcase scene has no panel to switch it.
     */
    class DemoOrbitComponent : public IComponent {
        BE_CLASS(DemoOrbitComponent, ICON = refresh - cw)
    public:
        DemoOrbitComponent() = default;
        ~DemoOrbitComponent() override = default;

        BE_REFLECT_FIELD BE_FIELD_ATTRS(tooltip("The point the node circles and looks at, in metres")) Vec3 _target{};
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 200), step(0.1), tooltip("The distance from the target's vertical line, in metres")) float _radius = 10.0f;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(-100, 100), step(0.1), tooltip("The height above the target, in metres")) float _height = 3.0f;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(-360, 360), step(0.5), tooltip("Degrees of turn per second; negative turns the other way")) float _degreesPerSecond = 6.0f;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(-360, 360), step(1), tooltip("The angle at the first update, in degrees; 0 stands on +Z")) float _startDegrees = 0.0f;

        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& e);

        /// The game time of the first update with a transform; none before it
        Optional<double> _begin;
    };

}  // namespace BECore::Demo
