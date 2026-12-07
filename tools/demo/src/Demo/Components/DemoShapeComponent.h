#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/GeometryVertex.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class CapsuleColliderComponent;
    class Chain2DColliderComponent;
    class DistanceJointComponent;
    class NodeBox;
    class Polygon2DColliderComponent;

}  // namespace BECore

namespace BECore::Demo {

    /**
     * @brief Draws the physics of its own node that no renderer of the engine draws: the capsule, polygon and chain colliders and the rod of a distance joint
     *
     * The components are read at every draw and placed through the boxes of the nodes, so a turned node, a body that moves and an inspector edit show.
     * A polygon is the convex hull of its points, as the physics makes it; a chain is a thick line along its points; a rod is such a line from one
     * anchor of the joint to the other, drawn where both of its paths lead to a node with a box. A disabled component is not drawn.
     */
    class DemoShapeComponent : public IComponent {
        BE_CLASS(DemoShapeComponent, ICON = pentagon, CATEGORY = render)
    public:
        DemoShapeComponent() = default;
        ~DemoShapeComponent() override = default;

        BE_REFLECT_FIELD Color _color{255, 255, 255, 255};

        void OnDraw() override;

    private:
        void AddCapsule(const NodeBox& box, const CapsuleColliderComponent& capsule);
        void AddPolygon(const NodeBox& box, const Polygon2DColliderComponent& polygon);
        void AddChain(const NodeBox& box, const Chain2DColliderComponent& chain);
        void AddRod(const DistanceJointComponent& joint);
        /// Where the anchor @p anchor of a joint is in the scene, on the node at @p path; empty when no node with a box is there
        [[nodiscard]] Optional<Vec2> FindAnchor(StringView path, Vec3 anchor);
        void AddLine(Vec2 from, Vec2 to);
        void AddVertex(Vec2 scenePoint);
        /// The triangles of the convex outline made of the vertices from @p first to the last one
        void FillFrom(size_t first);

        // Members, so that a steady frame allocates nothing
        Vector<GeometryVertex> _vertices;
        Vector<int> _indices;
        String _pathSegment;
    };

}  // namespace BECore::Demo
