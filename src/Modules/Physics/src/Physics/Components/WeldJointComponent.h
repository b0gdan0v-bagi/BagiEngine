#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Physics/Components/JointComponent.h>

namespace BECore {

    /**
     * @brief The two bodies are held as they are turned against each other when the joint is made, with their anchors together
     *
     * A hertz of 0 is rigid, as far as the solver gets there; above 0 the place (linear) or the turn (angular) gives way as a spring.
     */
    class WeldJointComponent : public JointComponent {
        BE_CLASS(WeldJointComponent, ICON = lock, CATEGORY = physics)
    public:
        WeldJointComponent() = default;
        ~WeldJointComponent() override = default;

        void BuildJoint(PhysicsJointBuilder& builder) const override;

    private:
        BE_REFLECT_FIELD float _linearHertz = 0.0f;
        BE_REFLECT_FIELD float _linearDampingRatio = 0.0f;
        BE_REFLECT_FIELD float _angularHertz = 0.0f;
        BE_REFLECT_FIELD float _angularDampingRatio = 0.0f;
    };

}  // namespace BECore
