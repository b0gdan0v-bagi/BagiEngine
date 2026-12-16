#pragma once

#include <BECore/Math/Quat.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>

namespace BECore {

    namespace SceneEvents {
        struct SceneUpdateEvent;
    }  // namespace SceneEvents

}  // namespace BECore

namespace BECore::Demo {

    /**
     * @brief Turns its node about +Y at a steady rate from the rotation the node had at the component's first update: a prop of the showcase scene.
     *
     * The turn is the speed times the game time since that first update, so the pose does not depend on the frame rate and a pause holds it. The written
     * rotation is `base * yaw(t)`, so the node turns about its own up axis, whatever it was tilted to. A node with no transform is left alone.
     *
     * Not stopped by the Animate toggle: the showcase scene has no panel to switch it.
     */
    class DemoSpinComponent : public IComponent {
        BE_CLASS(DemoSpinComponent, ICON = rotate - 3d)
    public:
        DemoSpinComponent() = default;
        ~DemoSpinComponent() override = default;

        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(-720, 720), step(1), tooltip("Degrees of turn per second; negative turns the other way")) float _degreesPerSecond = 30.0f;

        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;

    private:
        /// The state of the first update; none before it
        struct Start {
            double time = 0.0;
            Quat rotation;
        };

        void OnUpdate(const SceneEvents::SceneUpdateEvent& e);

        Optional<Start> _start;
    };

}  // namespace BECore::Demo
