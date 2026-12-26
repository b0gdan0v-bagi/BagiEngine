#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <Physics/Components/ColliderComponent.h>

namespace BECore {

    /**
     * @brief A line through points, for ground and walls: a shape of 2D alone, which a 3D world cannot take
     *
     * **One-sided.** Walking on screen from a point to the next one (+Y down), the solid side is on the left hand: a ground drawn from left to
     * right holds what is above it, and a `loop` drawn clockwise on screen holds what is outside, one drawn the other way what is inside. A scale
     * that mirrors the node keeps the solid side on the same side of the mirrored line.
     *
     * An open chain takes 2 points or more and runs smoothly past its ends, as if its end segments went on; a loop takes 3 or more. Points are
     * measured as the geometry of every collider; neighbours must be apart. A chain has no mass: a dynamic body cannot take it, and `density`
     * and `sensor` do not apply.
     */
    class Chain2DColliderComponent : public ColliderComponent {
        BE_CLASS(Chain2DColliderComponent, ICON = spline, CATEGORY = physics)
    public:
        Chain2DColliderComponent() = default;
        ~Chain2DColliderComponent() override = default;

        /// In scene units, before the scale of the node
        BE_CPP_ONLY("a call carries no Span") [[nodiscard]] Span<const Vec2> GetPoints() const {
            return {_points.data(), _points.size()};
        }
        /// True when the last point is joined to the first
        BE_CPP_ONLY("a script reads the field loop") [[nodiscard]] bool IsLoop() const {
            return _loop;
        }

        using ColliderComponent::BuildShape;
        void BuildShape(ColliderShapeBuilder& builder) const override;
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;

    private:
        BE_REFLECT_FIELD Vector<Vec2> _points;
        BE_REFLECT_FIELD bool _loop = false;
    };

}  // namespace BECore
