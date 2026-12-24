#include "SceneEllipseMesh.h"

#include <cmath>
#include <numbers>

namespace BECore {

    namespace {

        constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;

        [[nodiscard]] float Dot(Vec2 a, Vec2 b) {
            return a.x * b.x + a.y * b.y;
        }

    }  // namespace

    void SceneEllipseMesh::Build(Vec2 size, const Affine2D& boxToScene, const Color& color, float pixelsPerUnit) {
        _segments = 0;
        const Vec2 half = size * 0.5f;
        // The mapped ellipse is center + u * cos + v * sin; its semi-axes are the singular values of the matrix of u and v
        const Vec2 center = boxToScene.TransformPoint(half);
        const Vec2 u = boxToScene.axisX * half.x;
        const Vec2 v = boxToScene.axisY * half.y;
        const float uu = Dot(u, u);
        const float vv = Dot(v, v);
        const float major = std::sqrt((uu + vv + std::hypot(uu - vv, 2.0f * Dot(u, v))) * 0.5f);
        const float minor = std::abs(u.x * v.y - u.y * v.x) / major;
        if (!(major > 0.0f && minor > 0.0f && pixelsPerUnit > 0.0f) || !std::isfinite(major) || !center.IsFinite()) {
            return;
        }

        _segments = 4 * UIBoxMesh::CornerSegments(major * pixelsPerUnit);
        const float halfFeather = UIBoxMesh::kFeatherPixels / pixelsPerUnit * 0.5f;
        // minor^2 / major is the smallest radius of curvature: a ring moved further in would cross itself
        const float inset = std::min(halfFeather, minor * minor / major);
        const Color clear{color.r, color.g, color.b, 0};

        _vertices[0] = {center.x, center.y, color, 0.0f, 0.0f};
        for (int i = 0; i < _segments; ++i) {
            const float angle = kTwoPi * static_cast<float>(i) / static_cast<float>(_segments);
            const float cosine = std::cos(angle);
            const float sine = std::sin(angle);
            const Vec2 edge = center + u * cosine + v * sine;
            const Vec2 tangent = v * cosine - u * sine;
            Vec2 normal = Vec2{tangent.y, -tangent.x} * (1.0f / std::sqrt(Dot(tangent, tangent)));
            // A mirrored map turns the direction of travel around
            if (Dot(normal, edge - center) < 0.0f) {
                normal = normal * -1.0f;
            }
            const Vec2 inner = edge - normal * inset;
            const Vec2 outer = edge + normal * halfFeather;
            _vertices[1 + i] = {inner.x, inner.y, color, 0.0f, 0.0f};
            _vertices[1 + _segments + i] = {outer.x, outer.y, clear, 0.0f, 0.0f};

            const int next = (i + 1) % _segments;
            const int innerHere = 1 + i;
            const int innerNext = 1 + next;
            const int outerHere = 1 + _segments + i;
            const int outerNext = 1 + _segments + next;
            const int triangles[kIndicesPerSegment] = {0, innerHere, innerNext, innerHere, outerHere, outerNext, innerHere, outerNext, innerNext};
            std::copy(std::begin(triangles), std::end(triangles), _indices.begin() + i * kIndicesPerSegment);
        }
    }

}  // namespace BECore
