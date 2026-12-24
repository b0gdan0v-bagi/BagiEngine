#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Physics/Components/ModelColliderComponent.h>

namespace BECore {

    /**
     * @brief The convex hull of the vertices of a model, which only a 3D world has: a solid body of any type, a sensor too
     *
     * The shape is the smallest convex solid around every vertex of the model at rest (`ModelColliderComponent`), with its corners rounded by
     * a few centimetres (less for a small model). A concave model is filled in, unless it has collision parts (`UCX_` nodes,
     * `BECore/Model/CLAUDE.md`, "Collision parts"): then the shape is the union of one such hull per part, which contacts and sensors still
     * report as this one collider. A model or a part whose vertices lie in a plane or on a line has no volume and gives no shape. Colliders
     * made in the same step from the same model at the same size share one cook. `density` is per cubic metre of the hull, as for a box.
     */
    class ConvexHullColliderComponent : public ModelColliderComponent {
        BE_CLASS(ConvexHullColliderComponent, ICON = hexagon, CATEGORY = physics)
    public:
        ConvexHullColliderComponent() = default;
        ~ConvexHullColliderComponent() override = default;

        using ModelColliderComponent::BuildShape;
        void BuildShape(ColliderShapeBuilder3D& builder) const override;
    };

}  // namespace BECore
