#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <Physics/Components/ColliderComponent.h>

namespace BECore {

    /**
     * @brief A convex polygon of the XY plane of the node, a shape of 2D alone
     *
     * The shape is the convex hull of `points`, of which there are 3 to 8 (Box2D's most), each measured as the geometry of every collider: from the
     * centre of the node's box moved by the offset. A point the hull leaves out is a warning; a bad number of points, or none that spans an area,
     * is an error and no shape.
     */
    class Polygon2DColliderComponent : public ColliderComponent {
        BE_CLASS(Polygon2DColliderComponent, ICON = pentagon, CATEGORY = physics)
    public:
        Polygon2DColliderComponent() = default;
        ~Polygon2DColliderComponent() override = default;

        /// In scene units, before the scale of the node
        BE_CPP_ONLY("a call carries no Span") [[nodiscard]] Span<const Vec2> GetPoints() const {
            return {_points.data(), _points.size()};
        }

        using ColliderComponent::BuildShape;
        void BuildShape(ColliderShapeBuilder& builder) const override;

    private:
        BE_REFLECT_FIELD Vector<Vec2> _points;
    };

}  // namespace BECore
