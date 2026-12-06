#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Utils/EnumUtils.h>
#include <Physics/Components/ColliderComponent.h>
#include <cstdint>

namespace BECore {

    /// The axis of its node a capsule lies along. Z points into the 2D scene
    CORE_ENUM(CapsuleAxis, uint8_t, X, Y, Z)

    /**
     * @brief A segment along an axis of the node with round ends, which in 2D is a stadium; a circle along Z, and when `height` is not above twice
     * the radius
     *
     * `height` is the length from end to end. A `radius` of 0 is half the side of the node's box across the axis (the smaller side along Z), a
     * `height` of 0 the side along it.
     */
    class CapsuleColliderComponent : public ColliderComponent {
        BE_CLASS(CapsuleColliderComponent, ICON = pill, CATEGORY = physics)
    public:
        CapsuleColliderComponent() = default;
        ~CapsuleColliderComponent() override = default;

        /// In scene units, before the scale of the node, as the height
        [[nodiscard]] float GetRadius() const {
            return _radius;
        }
        [[nodiscard]] float GetHeight() const {
            return _height;
        }
        [[nodiscard]] CapsuleAxis GetAxis() const {
            return _axis;
        }

        void BuildShape(ColliderShapeBuilder& builder) const override;

    private:
        BE_REFLECT_FIELD float _radius = 0.0f;
        BE_REFLECT_FIELD float _height = 0.0f;
        BE_REFLECT_FIELD CapsuleAxis _axis = CapsuleAxis::Y;
    };

}  // namespace BECore
