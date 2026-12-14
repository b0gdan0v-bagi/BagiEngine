#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Physics/Components/ModelColliderComponent.h>

namespace BECore {

    /**
     * @brief The triangles of a model as one solid shape, for ground and scenery, which only a 3D world has
     *
     * The shape is the model at rest (`ModelColliderComponent`) as it is drawn, concave and hollow, and **one-sided**: a triangle holds what is on
     * the side it faces (the side its corners turn counter-clockwise to), and a body whose centre is behind it meets none of it, so a floor has
     * its triangles facing up. A mesh has no mass, so it takes a **Static or Kinematic** body only (a dynamic one gives no shape and an error:
     * take a `ConvexHullColliderComponent`), `density` does not apply, and it cannot be a `sensor` (an error). **A contact of a mesh is per
     * triangle**: a body that rolls over the edge between two triangles ends one touch and begins another with this collider, as one walking
     * along a 2D chain does per segment.
     */
    class MeshColliderComponent : public ModelColliderComponent {
        BE_CLASS(MeshColliderComponent, ICON = mountain, CATEGORY = physics)
    public:
        MeshColliderComponent() = default;
        ~MeshColliderComponent() override = default;

        using ModelColliderComponent::BuildShape;
        void BuildShape(ColliderShapeBuilder3D& builder) const override;
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;
    };

}  // namespace BECore
