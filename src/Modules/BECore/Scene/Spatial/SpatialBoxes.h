#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Math/Ray3.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>

namespace BECore {

    class MeshRendererComponent;
    class ModelRendererComponent;

    /// One oriented box around what a renderer component draws: what a pick tests and a click aims at
    struct SpatialBox {
        Mat4 world;  ///< from the space of the box to the world
        Vec3 center;
        Vec3 halfExtents;
        bool isOneSided = false;   ///< a rectangle in XZ that is drawn, and so hit, from one side only
        float rounding = 0.0f;     ///< the radius of the rounded edges and corners, at most the smallest half extent
        bool isEllipsoid = false;  ///< what is drawn is the ellipsoid that fills the box
    };

    /// The box of a mesh renderer; none for a size that draws nothing
    void VisitSpatialBoxes(const MeshRendererComponent& component, FunctionRef<void(const SpatialBox&)> visit);

    /// The boxes of a model renderer in its pose (VisitPosedBounds()); none without a model
    void VisitSpatialBoxes(const ModelRendererComponent& component, FunctionRef<void(const SpatialBox&)> visit);

    /// The parameter at which @p ray enters the drawn side of @p box (Ray3::EnterRoundedBox() or EnterEllipsoid()); empty when it does not, or the matrix has no inverse
    [[nodiscard]] Optional<float> EnterSpatialBox(const SpatialBox& box, const Ray3& ray);

}  // namespace BECore
