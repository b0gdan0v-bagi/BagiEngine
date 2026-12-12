#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Mat4.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Renderer/GeometryVertex.h>
#include <BECore/Renderer/Render3D/Camera3D.h>
#include <BECore/Renderer/ViewTransform.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /**
     * @brief The triangles of one wireframe seen through a 3D camera, in scene units of the 2D draws, from lines given in the units of the 3D world
     *
     * The picture is that of the 3D pass: the camera covers the whole output, so its aspect is the output's. Nothing is hidden behind a mesh. A line
     * is cut to what the camera shows and is as wide in output pixels whatever the view scale. A world keeps one and reuses its storage, so a steady
     * frame allocates nothing.
     */
    class PhysicsWireframe3D {
    public:
        /// Empties the buffer for a draw through @p camera onto an output of @p outputSize pixels, whose scene units @p view maps. An output with no
        /// area takes nothing
        void Begin(const Camera3D& camera, const Vec2& outputSize, const ViewTransform& view);

        void AddLine(const Vec3& from, const Vec3& to, const Color& color);
        /// A square of @p pixels output pixels about @p point, nothing for a point the camera does not show
        void AddPoint(const Vec3& point, float pixels, const Color& color);
        /// The part of the circle about @p center in the plane of the unit vectors @p axisX and @p axisY, from @p axisX towards @p axisY by
        /// @p sweep radians
        void AddArc(const Vec3& center, const Vec3& axisX, const Vec3& axisY, float radius, float sweep, const Color& color);
        void AddCircle(const Vec3& center, const Vec3& axisX, const Vec3& axisY, float radius, const Color& color);
        /// The 12 edges of the box about @p center with the half sides @p halfX, @p halfY and @p halfZ, which carry its turn
        void AddBox(const Vec3& center, const Vec3& halfX, const Vec3& halfY, const Vec3& halfZ, const Color& color);
        /// The box along the axes from @p low to @p high
        void AddBounds(const Vec3& low, const Vec3& high, const Color& color);

        [[nodiscard]] Span<const GeometryVertex> GetVertices() const {
            return {_vertices.data(), _vertices.size()};
        }
        [[nodiscard]] Span<const int> GetIndices() const {
            return {_indices.data(), _indices.size()};
        }

    private:
        /// Two triangles of the corners in output pixels, given around the quad
        void AddQuad(const Vec2& a, const Vec2& b, const Vec2& c, const Vec2& d, const Color& color);

        Vector<GeometryVertex> _vertices;
        Vector<int> _indices;
        Mat4 _viewProjection;
        Vec2 _outputSize;
        ViewTransform _view;
    };

}  // namespace BECore
