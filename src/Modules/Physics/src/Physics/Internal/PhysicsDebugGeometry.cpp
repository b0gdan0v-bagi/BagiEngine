#include "PhysicsDebugGeometry.h"

#include <cmath>

namespace BECore {

    namespace {

        /// The SDL software renderer truncates the corners of a triangle to whole pixels: a narrower line could vanish there
        constexpr float kLinePixels = 1.5f;
        /// The segments of a full circle
        constexpr int kCircleSegments = 24;
        /// In metres, of the two lines of a transform
        constexpr float kAxisLength = 0.2f;

        Color ToColor(b2HexColor color) {
            const uint32_t value = static_cast<uint32_t>(color);
            return {static_cast<uint8_t>(value >> 16), static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value), 255};
        }

        PhysicsDebugGeometry& Buffer(void* context) {
            return *static_cast<PhysicsDebugGeometry*>(context);
        }

        b2Transform ToTransform(b2WorldTransform transform) {
            return {b2ToVec2(transform.p), transform.q};
        }

        void DrawPolygon(b2WorldTransform transform, const b2Vec2* points, int count, b2HexColor color, void* context) {
            Buffer(context).AddPolygon(ToTransform(transform), {points, static_cast<size_t>(count)}, 0.0f, color);
        }

        void DrawSolidPolygon(b2WorldTransform transform, const b2Vec2* points, int count, float radius, b2HexColor color, void* context) {
            Buffer(context).AddPolygon(ToTransform(transform), {points, static_cast<size_t>(count)}, radius, color);
        }

        void DrawCircle(b2Pos center, float radius, b2HexColor color, void* context) {
            Buffer(context).AddCircle(b2ToVec2(center), radius, color);
        }

        void DrawSolidCircle(b2WorldTransform transform, b2Vec2 center, float radius, b2HexColor color, void* context) {
            Buffer(context).AddTurnedCircle(ToTransform(transform), center, radius, color);
        }

        void DrawSolidCapsule(b2Pos center1, b2Pos center2, float radius, b2HexColor color, void* context) {
            Buffer(context).AddCapsule(b2ToVec2(center1), b2ToVec2(center2), radius, color);
        }

        void DrawLine(b2Pos from, b2Pos to, b2HexColor color, void* context) {
            Buffer(context).AddLine(b2ToVec2(from), b2ToVec2(to), color);
        }

        void DrawTransform(b2WorldTransform transform, void* context) {
            Buffer(context).AddAxes(ToTransform(transform));
        }

        void DrawPoint(b2Pos point, float size, b2HexColor color, void* context) {
            Buffer(context).AddPoint(b2ToVec2(point), size, color);
        }

        void DrawBounds(b2AABB bounds, b2HexColor color, void* context) {
            Buffer(context).AddBounds(bounds, color);
        }

    }  // namespace

    void PhysicsDebugGeometry::Begin(float unitsPerMeter, float pixelsPerUnit) {
        _vertices.clear();
        _indices.clear();
        _unitsPerMeter = unitsPerMeter;
        _pixel = 1.0f / pixelsPerUnit;
    }

    void PhysicsDebugGeometry::AddLine(b2Vec2 from, b2Vec2 to, b2HexColor color) {
        const b2Vec2 start = ToScene(from);
        const b2Vec2 end = ToScene(to);
        const b2Vec2 side = b2MulSV(0.5f * kLinePixels * _pixel, b2RightPerp(b2Normalize(b2Sub(end, start))));
        AddQuad(b2Add(start, side), b2Add(end, side), b2Sub(end, side), b2Sub(start, side), ToColor(color));
    }

    void PhysicsDebugGeometry::AddPoint(b2Vec2 point, float pixels, b2HexColor color) {
        const b2Vec2 center = ToScene(point);
        const float half = 0.5f * pixels * _pixel;
        AddQuad({center.x - half, center.y - half}, {center.x + half, center.y - half}, {center.x + half, center.y + half}, {center.x - half, center.y + half}, ToColor(color));
    }

    void PhysicsDebugGeometry::AddPolygon(const b2Transform& transform, Span<const b2Vec2> points, float radius, b2HexColor color) {
        const size_t count = points.size();
        for (size_t i = 0; i < count; ++i) {
            const b2Vec2 from = b2TransformPoint(transform, points[i]);
            const b2Vec2 to = b2TransformPoint(transform, points[(i + 1) % count]);
            if (!(radius > 0.0f)) {
                AddLine(from, to, color);
                continue;
            }
            const b2Vec2 normal = b2Normalize(b2RightPerp(b2Sub(to, from)));
            const b2Vec2 next = b2TransformPoint(transform, points[(i + 2) % count]);
            const b2Vec2 nextNormal = b2Normalize(b2RightPerp(b2Sub(next, to)));
            AddLine(b2MulAdd(from, radius, normal), b2MulAdd(to, radius, normal), color);
            AddArc(to, radius, normal, b2Atan2(b2Cross(normal, nextNormal), b2Dot(normal, nextNormal)), color);
        }
    }

    void PhysicsDebugGeometry::AddCircle(b2Vec2 center, float radius, b2HexColor color) {
        AddArc(center, radius, {1.0f, 0.0f}, 2.0f * B2_PI, color);
    }

    void PhysicsDebugGeometry::AddTurnedCircle(const b2Transform& transform, b2Vec2 center, float radius, b2HexColor color) {
        const b2Vec2 world = b2TransformPoint(transform, center);
        AddCircle(world, radius, color);
        AddLine(world, b2MulAdd(world, radius, b2Rot_GetXAxis(transform.q)), color);
    }

    void PhysicsDebugGeometry::AddCapsule(b2Vec2 center1, b2Vec2 center2, float radius, b2HexColor color) {
        const b2Vec2 side = b2RightPerp(b2Normalize(b2Sub(center2, center1)));
        const b2Vec2 other = b2Neg(side);
        AddLine(b2MulAdd(center1, radius, side), b2MulAdd(center2, radius, side), color);
        AddArc(center2, radius, side, B2_PI, color);
        AddLine(b2MulAdd(center2, radius, other), b2MulAdd(center1, radius, other), color);
        AddArc(center1, radius, other, B2_PI, color);
    }

    void PhysicsDebugGeometry::AddAxes(const b2Transform& transform) {
        AddLine(transform.p, b2MulAdd(transform.p, kAxisLength, b2Rot_GetXAxis(transform.q)), b2_colorRed);
        AddLine(transform.p, b2MulAdd(transform.p, kAxisLength, b2Rot_GetYAxis(transform.q)), b2_colorGreen);
    }

    void PhysicsDebugGeometry::AddBounds(const b2AABB& bounds, b2HexColor color) {
        const b2Vec2 low = bounds.lowerBound;
        const b2Vec2 high = bounds.upperBound;
        AddLine(low, {high.x, low.y}, color);
        AddLine({high.x, low.y}, high, color);
        AddLine(high, {low.x, high.y}, color);
        AddLine({low.x, high.y}, low, color);
    }

    b2DebugDraw PhysicsDebugGeometry::MakeCallbacks() {
        b2DebugDraw draw = b2DefaultDebugDraw();
        draw.DrawPolygonFcn = &DrawPolygon;
        draw.DrawSolidPolygonFcn = &DrawSolidPolygon;
        draw.DrawCircleFcn = &DrawCircle;
        draw.DrawSolidCircleFcn = &DrawSolidCircle;
        draw.DrawSolidCapsuleFcn = &DrawSolidCapsule;
        draw.DrawLineFcn = &DrawLine;
        draw.DrawTransformFcn = &DrawTransform;
        draw.DrawPointFcn = &DrawPoint;
        draw.DrawBoundsFcn = &DrawBounds;
        draw.context = this;
        return draw;
    }

    void PhysicsDebugGeometry::AddArc(b2Vec2 center, float radius, b2Vec2 from, float sweep, b2HexColor color) {
        const int segments = eastl::max(1, static_cast<int>(std::ceil(std::abs(sweep) / (2.0f * B2_PI) * kCircleSegments)));
        const b2Rot step = b2MakeRot(sweep / static_cast<float>(segments));
        b2Vec2 direction = from;
        b2Vec2 previous = b2MulAdd(center, radius, direction);
        for (int i = 0; i < segments; ++i) {
            direction = b2RotateVector(step, direction);
            const b2Vec2 next = b2MulAdd(center, radius, direction);
            AddLine(previous, next, color);
            previous = next;
        }
    }

    void PhysicsDebugGeometry::AddQuad(b2Vec2 a, b2Vec2 b, b2Vec2 c, b2Vec2 d, const Color& color) {
        const int first = static_cast<int>(_vertices.size());
        for (const b2Vec2 corner : {a, b, c, d}) {
            _vertices.push_back({corner.x, corner.y, color});
        }
        for (const int index : {0, 1, 2, 0, 2, 3}) {
            _indices.push_back(first + index);
        }
    }

}  // namespace BECore
