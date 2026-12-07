#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/GeometryVertex.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class CapsuleColliderComponent;
    class Chain2DColliderComponent;
    class NodeBox;
    class Polygon2DColliderComponent;

}  // namespace BECore

namespace BECore::Demo {

    /**
     * @brief Fills the capsule, polygon and chain colliders of its own node, which no renderer of the engine draws
     *
     * The colliders are read at every draw and placed through the box of the node, so a turned node, a body that moves and an inspector edit show.
     * A polygon is the convex hull of its points, as the physics makes it; a chain is a thick line along its points. A disabled collider is not drawn.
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
        void AddVertex(Vec2 scenePoint);
        /// The triangles of the convex outline made of the vertices from @p first to the last one
        void FillFrom(size_t first);

        // Members, so that a steady frame allocates nothing
        Vector<GeometryVertex> _vertices;
        Vector<int> _indices;
    };

}  // namespace BECore::Demo
