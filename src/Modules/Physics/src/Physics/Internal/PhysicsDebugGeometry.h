#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Renderer/GeometryVertex.h>
#include <BECore/Types/Types.h>
#include <box2d/math_functions.h>
#include <box2d/types.h>

namespace BECore {

    /**
     * @brief The triangles of one debug draw, in scene units, from shapes given in Box2D's metres
     *
     * A line and a point are as wide in output pixels whatever the view scale. A world keeps one and reuses its storage, so a steady frame
     * allocates nothing.
     */
    class PhysicsDebugGeometry {
    public:
        /// Empties the buffer for a draw with @p unitsPerMeter scene units per metre and @p pixelsPerUnit output pixels per scene unit
        void Begin(float unitsPerMeter, float pixelsPerUnit);

        void AddLine(b2Vec2 from, b2Vec2 to, b2HexColor color);
        /// A square of @p pixels output pixels about @p point
        void AddPoint(b2Vec2 point, float pixels, b2HexColor color);
        /// The closed outline of @p points under @p transform, @p radius around them; the points go counter-clockwise, as Box2D's
        void AddPolygon(const b2Transform& transform, Span<const b2Vec2> points, float radius, b2HexColor color);
        void AddCircle(b2Vec2 center, float radius, b2HexColor color);
        /// A circle at @p center of @p transform with a radius along its X axis, which shows the turn
        void AddTurnedCircle(const b2Transform& transform, b2Vec2 center, float radius, b2HexColor color);
        void AddCapsule(b2Vec2 center1, b2Vec2 center2, float radius, b2HexColor color);
        /// The two axes of @p transform
        void AddAxes(const b2Transform& transform);
        void AddBounds(const b2AABB& bounds, b2HexColor color);

        /// Box2D's callbacks into this buffer; text is left out. What is drawn, and where, is the caller's to set
        [[nodiscard]] b2DebugDraw MakeCallbacks();

        [[nodiscard]] Span<const GeometryVertex> GetVertices() const {
            return {_vertices.data(), _vertices.size()};
        }
        [[nodiscard]] Span<const int> GetIndices() const {
            return {_indices.data(), _indices.size()};
        }

    private:
        [[nodiscard]] b2Vec2 ToScene(b2Vec2 point) const {
            return b2MulSV(_unitsPerMeter, point);
        }
        /// The part of a circle from the direction @p from, counter-clockwise by @p sweep radians
        void AddArc(b2Vec2 center, float radius, b2Vec2 from, float sweep, b2HexColor color);
        /// Two triangles of the corners in scene units, given around the quad
        void AddQuad(b2Vec2 a, b2Vec2 b, b2Vec2 c, b2Vec2 d, const Color& color);

        Vector<GeometryVertex> _vertices;
        Vector<int> _indices;
        float _unitsPerMeter = 1.0f;
        float _pixel = 1.0f;  // an output pixel in scene units
    };

}  // namespace BECore
