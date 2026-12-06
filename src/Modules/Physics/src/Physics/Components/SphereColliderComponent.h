#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Physics/Components/ColliderComponent.h>

namespace BECore {

    /// A ball, which in 2D is a circle. A `radius` of 0 is half the smaller side of the node's box
    class SphereColliderComponent : public ColliderComponent {
        BE_CLASS(SphereColliderComponent, ICON = circle, CATEGORY = physics)
    public:
        SphereColliderComponent() = default;
        ~SphereColliderComponent() override = default;

        /// In scene units, before the scale of the node
        [[nodiscard]] float GetRadius() const {
            return _radius;
        }

        void BuildShape(ColliderShapeBuilder& builder) const override;

    private:
        BE_REFLECT_FIELD float _radius = 0.0f;
    };

}  // namespace BECore
