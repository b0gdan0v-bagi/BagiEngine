#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Memory/Pooled.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <EASTL/algorithm.h>
#include <Physics/Components/ColliderComponent.h>

namespace BECore {

    /// A ball, which in 2D is a circle. A `radius` of 0 is half the smaller side of the node's box
    class SphereColliderComponent : public ColliderComponent {
        BE_CLASS(SphereColliderComponent, ICON = circle, CATEGORY = physics)
    public:
        BE_POOLED_SINGLE_THREAD(SphereColliderComponent)

        SphereColliderComponent() = default;
        ~SphereColliderComponent() override = default;

        /// In scene units, before the scale of the node
        BE_CPP_ONLY("a script reads the field radius") [[nodiscard]] float GetRadius() const {
            return _radius;
        }
        BE_CPP_ONLY("a script writes the field radius") void SetRadius(float radius);

        /// The radius of the shape of a stored @p radius on a node whose box is @p box
        [[nodiscard]] static float FitRadius(float radius, Vec2 box) {
            return radius != 0.0f ? radius : 0.5f * eastl::min(box.x, box.y);
        }

        void BuildShape(ColliderShapeBuilder& builder) const override;
        void BuildShape(ColliderShapeBuilder3D& builder) const override;

    private:
        BE_REFLECT_FIELD float _radius = 0.0f;
    };

}  // namespace BECore
