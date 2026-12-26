#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Utils/EnumUtils.h>
#include <EASTL/algorithm.h>
#include <Physics/Components/ColliderComponent.h>
#include <cstdint>

namespace BECore {

    /// The axis of its node a capsule lies along. Z points into the 2D scene, where a capsule along it is a circle
    CORE_ENUM(CapsuleAxis, uint8_t, X, Y, Z)

    /**
     * @brief A segment along an axis of the node with round ends, which in 2D is a stadium; a circle along Z, and when `height` is not above twice
     * the radius
     *
     * `height` is the length from end to end. A `radius` of 0 is half the side of the node's box across the axis (the smaller side along Z), a
     * `height` of 0 the side along it. In a 3D world the capsule lies along any of the three axes, Z too (it is no circle there), and a node's
     * box has no depth: a radius of 0 is half the smaller side of the box, a height of 0 along Z the smaller side.
     */
    class CapsuleColliderComponent : public ColliderComponent {
        BE_CLASS(CapsuleColliderComponent, ICON = pill, CATEGORY = physics)
    public:
        CapsuleColliderComponent() = default;
        ~CapsuleColliderComponent() override = default;

        /// In scene units, before the scale of the node, as the height
        BE_CPP_ONLY("a script reads the field radius") [[nodiscard]] float GetRadius() const {
            return _radius;
        }
        BE_CPP_ONLY("a script reads the field height") [[nodiscard]] float GetHeight() const {
            return _height;
        }
        BE_CPP_ONLY("a script reads the field axis") [[nodiscard]] CapsuleAxis GetAxis() const {
            return _axis;
        }
        BE_CPP_ONLY("a script writes the field radius") void SetRadius(float radius);
        BE_CPP_ONLY("a script writes the field height") void SetHeight(float height);

        /// The radius of the shape of a stored @p radius along @p axis on a node whose box is @p box
        [[nodiscard]] static float FitRadius(float radius, CapsuleAxis axis, Vec2 box) {
            const float across = axis == CapsuleAxis::Z ? eastl::min(box.x, box.y) : (axis == CapsuleAxis::X ? box.y : box.x);
            return radius != 0.0f ? radius : 0.5f * across;
        }
        /// As FitRadius(), for the height; along Z nothing reads it
        [[nodiscard]] static float FitHeight(float height, CapsuleAxis axis, Vec2 box) {
            return height != 0.0f ? height : (axis == CapsuleAxis::X ? box.x : box.y);
        }

        /// The radius of the shape in a 3D world: a stored @p radius of 0 is half the smaller side of the box, whatever the axis
        [[nodiscard]] static float FitRadius3D(float radius, Vec2 box) {
            return radius != 0.0f ? radius : 0.5f * eastl::min(box.x, box.y);
        }
        /// The height in a 3D world: a stored @p height of 0 is the side of the box along @p axis, the smaller side along Z
        [[nodiscard]] static float FitHeight3D(float height, CapsuleAxis axis, Vec2 box) {
            return height != 0.0f ? height : (axis == CapsuleAxis::X ? box.x : (axis == CapsuleAxis::Y ? box.y : eastl::min(box.x, box.y)));
        }

        void BuildShape(ColliderShapeBuilder& builder) const override;
        void BuildShape(ColliderShapeBuilder3D& builder) const override;

    private:
        BE_REFLECT_FIELD float _radius = 0.0f;
        BE_REFLECT_FIELD float _height = 0.0f;
        BE_REFLECT_FIELD CapsuleAxis _axis = CapsuleAxis::Y;
    };

}  // namespace BECore
