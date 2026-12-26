#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <EASTL/algorithm.h>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/PhysicsVec3.h>

namespace BECore {

    /**
     * @brief A box along the axes of the node, which in 2D is a rectangle
     *
     * An x or a y of `size` that is 0 is that side of the node's box (RectComponent); in 3D a z that is 0 is the smaller of the two.
     */
    class BoxColliderComponent : public ColliderComponent {
        BE_CLASS(BoxColliderComponent, ICON = square - dashed, CATEGORY = physics)
    public:
        BoxColliderComponent() = default;
        ~BoxColliderComponent() override = default;

        /// The full sides in scene units, before the scale of the node
        BE_CPP_ONLY("a script reads the field size") [[nodiscard]] Vec3 GetSize() const {
            return _size;
        }
        BE_CPP_ONLY("a script writes the field size") void SetSize(const Vec3& size);

        /// The sides of the shape of a stored @p size on a node whose box is @p box
        [[nodiscard]] static Vec2 FitSize(const Vec3& size, Vec2 box) {
            return {size.x != 0.0f ? size.x : box.x, size.y != 0.0f ? size.y : box.y};
        }

        /// As FitSize(), with the z that is 0 the smaller of the two sides of the box: a 3D node has no depth of its own
        [[nodiscard]] static Vec3 FitSize3D(const Vec3& size, Vec2 box) {
            const Vec2 sides = FitSize(size, box);
            return {sides.x, sides.y, size.z != 0.0f ? size.z : eastl::min(box.x, box.y)};
        }

        void BuildShape(ColliderShapeBuilder& builder) const override;
        void BuildShape(ColliderShapeBuilder3D& builder) const override;

    private:
        BE_REFLECT_FIELD PhysicsVec3 _size;
    };

}  // namespace BECore
