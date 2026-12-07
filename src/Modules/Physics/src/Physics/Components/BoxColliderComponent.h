#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/PhysicsVec3.h>

namespace BECore {

    /// A box along the axes of the node, which in 2D is a rectangle. An x or a y of `size` that is 0 is that side of the node's box (RectComponent)
    class BoxColliderComponent : public ColliderComponent {
        BE_CLASS(BoxColliderComponent, ICON = square - dashed, CATEGORY = physics)
    public:
        BoxColliderComponent() = default;
        ~BoxColliderComponent() override = default;

        /// The full sides in scene units, before the scale of the node
        [[nodiscard]] Vec3 GetSize() const {
            return _size;
        }

        void BuildShape(ColliderShapeBuilder& builder) const override;

    private:
        BE_REFLECT_FIELD PhysicsVec3 _size;
    };

}  // namespace BECore
