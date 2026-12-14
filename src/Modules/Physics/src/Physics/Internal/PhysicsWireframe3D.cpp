#include "PhysicsWireframe3D.h"

#include <BECore/Math/Vec4.h>
#include <Physics/Internal/PhysicsDebugStyle.h>
#include <cmath>
#include <numbers>

namespace BECore {

    namespace {

        constexpr size_t kClipPlanes = 6;
        constexpr float kFullTurn = 2.0f * std::numbers::pi_v<float>;

        /// How far inside each plane of the frustum @p point of clip space is (depth from 0 to w), negative outside
        Array<float, kClipPlanes> DistancesInside(const Vec4& point) {
            return {point.z, point.w - point.z, point.w + point.x, point.w - point.x, point.w + point.y, point.w - point.y};
        }

        /// The pixel of the output that shows @p point, which lies inside the frustum
        Vec2 ToOutput(const Vec4& point, const Vec2& outputSize) {
            return {(point.x / point.w + 1.0f) * 0.5f * outputSize.x, (1.0f - point.y / point.w) * 0.5f * outputSize.y};
        }

        /// False for what is not a number: it passes every clip plane
        bool IsFinite(const Vec2& point) {
            return std::isfinite(point.x) && std::isfinite(point.y);
        }

    }  // namespace

    void PhysicsWireframe3D::Begin(const Camera3D& camera, const Vec2& outputSize, const ViewTransform& view) {
        _vertices.clear();
        _indices.clear();
        _outputSize = outputSize.x > 0.0f && outputSize.y > 0.0f ? outputSize : Vec2{};
        _view = view;
        if (_outputSize.y > 0.0f) {
            _viewProjection = camera.ProjectionMatrix(_outputSize.x / _outputSize.y) * camera.ViewMatrix();
        }
    }

    void PhysicsWireframe3D::AddLine(const Vec3& from, const Vec3& to, const Color& color) {
        if (!(_outputSize.y > 0.0f)) {
            return;
        }
        // Cut in clip space, before the divide: an end behind the camera would come out on the wrong side, and one far aside as a huge coordinate
        const Vec4 start = _viewProjection * Vec4(from, 1.0f);
        const Vec4 end = _viewProjection * Vec4(to, 1.0f);
        const Array<float, kClipPlanes> startInside = DistancesInside(start);
        const Array<float, kClipPlanes> endInside = DistancesInside(end);
        float enter = 0.0f;
        float leave = 1.0f;
        for (size_t plane = 0; plane < kClipPlanes; ++plane) {
            const float a = startInside[plane];
            const float b = endInside[plane];
            if (a < 0.0f && b < 0.0f) {
                return;
            }
            if (a < 0.0f) {
                enter = eastl::max(enter, a / (a - b));
            } else if (b < 0.0f) {
                leave = eastl::min(leave, a / (a - b));
            }
        }
        if (enter > leave) {
            return;
        }
        const Vec4 step = end - start;
        const Vec2 first = ToOutput(start + step * enter, _outputSize);
        const Vec2 last = ToOutput(start + step * leave, _outputSize);
        const float x = last.x - first.x;
        const float y = last.y - first.y;
        const float length = std::sqrt(x * x + y * y);
        // A line seen end on has no direction to be widened across
        if (!IsFinite(first) || !IsFinite(last) || !(length > 0.0f)) {
            return;
        }
        const float half = 0.5f * kDebugLinePixels / length;
        const Vec2 side{-y * half, x * half};
        AddQuad({first.x + side.x, first.y + side.y}, {last.x + side.x, last.y + side.y}, {last.x - side.x, last.y - side.y}, {first.x - side.x, first.y - side.y}, color);
    }

    void PhysicsWireframe3D::AddPoint(const Vec3& point, float pixels, const Color& color) {
        if (!(_outputSize.y > 0.0f)) {
            return;
        }
        const Vec4 clip = _viewProjection * Vec4(point, 1.0f);
        for (const float distance : DistancesInside(clip)) {
            if (distance < 0.0f) {
                return;
            }
        }
        const Vec2 center = ToOutput(clip, _outputSize);
        if (!IsFinite(center)) {
            return;
        }
        const float half = 0.5f * pixels;
        AddQuad({center.x - half, center.y - half}, {center.x + half, center.y - half}, {center.x + half, center.y + half}, {center.x - half, center.y + half}, color);
    }

    void PhysicsWireframe3D::AddArc(const Vec3& center, const Vec3& axisX, const Vec3& axisY, float radius, float sweep, const Color& color) {
        const int segments = eastl::max(1, static_cast<int>(std::ceil(std::abs(sweep) / kFullTurn * kDebugCircleSegments)));
        const float step = sweep / static_cast<float>(segments);
        Vec3 previous = center + axisX * radius;
        for (int i = 1; i <= segments; ++i) {
            const float angle = step * static_cast<float>(i);
            const Vec3 next = center + (axisX * std::cos(angle) + axisY * std::sin(angle)) * radius;
            AddLine(previous, next, color);
            previous = next;
        }
    }

    void PhysicsWireframe3D::AddCircle(const Vec3& center, const Vec3& axisX, const Vec3& axisY, float radius, const Color& color) {
        AddArc(center, axisX, axisY, radius, kFullTurn, color);
    }

    void PhysicsWireframe3D::AddBox(const Vec3& center, const Vec3& halfX, const Vec3& halfY, const Vec3& halfZ, const Color& color) {
        // A bit of the number of a corner picks the side of one axis
        const auto corner = [&](uint32_t number) { return center + ((number & 1u) != 0 ? halfX : -halfX) + ((number & 2u) != 0 ? halfY : -halfY) + ((number & 4u) != 0 ? halfZ : -halfZ); };
        for (const uint32_t axis : {1u, 2u, 4u}) {
            for (uint32_t number = 0; number < 8; ++number) {
                if ((number & axis) == 0) {
                    AddLine(corner(number), corner(number | axis), color);
                }
            }
        }
    }

    void PhysicsWireframe3D::AddBounds(const Vec3& low, const Vec3& high, const Color& color) {
        const Vec3 half = (high - low) * 0.5f;
        AddBox(low + half, {half.x, 0.0f, 0.0f}, {0.0f, half.y, 0.0f}, {0.0f, 0.0f, half.z}, color);
    }

    void PhysicsWireframe3D::AddQuad(const Vec2& a, const Vec2& b, const Vec2& c, const Vec2& d, const Color& color) {
        const int first = static_cast<int>(_vertices.size());
        for (const Vec2& corner : {a, b, c, d}) {
            _vertices.push_back({_view.ToViewX(corner.x), _view.ToViewY(corner.y), color});
        }
        for (const int index : {0, 1, 2, 0, 2, 3}) {
            _indices.push_back(first + index);
        }
    }

}  // namespace BECore
