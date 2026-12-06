#include "ColliderShapeBuilder.h"

#include <box2d/box2d.h>
#include <cmath>

namespace BECore {

    namespace {

        /// A side or a radius in metres that Box2D can hold
        bool IsUsableLength(float metres) {
            return std::isfinite(metres) && metres >= B2_LINEAR_SLOP;
        }

    }  // namespace

    b2Vec2 ColliderShapeBuilder::GetCenter() const {
        return {_placement.center.x * _placement.scale.x / _placement.unitsPerMeter, _placement.center.y * _placement.scale.y / _placement.unitsPerMeter};
    }

    void ColliderShapeBuilder::AddCircle(float radius) {
        const float scale = eastl::max(std::abs(_placement.scale.x), std::abs(_placement.scale.y));
        const b2Circle circle{GetCenter(), radius * scale / _placement.unitsPerMeter};
        if (IsUsableLength(circle.radius) && b2IsValidVec2(circle.center)) {
            _shape = b2CreateCircleShape(_body, &_definition, &circle);
        }
    }

    void ColliderShapeBuilder::AddBox(Vec2 size) {
        const float halfWidth = 0.5f * std::abs(size.x * _placement.scale.x) / _placement.unitsPerMeter;
        const float halfHeight = 0.5f * std::abs(size.y * _placement.scale.y) / _placement.unitsPerMeter;
        const b2Vec2 center = GetCenter();
        if (IsUsableLength(halfWidth) && IsUsableLength(halfHeight) && b2IsValidVec2(center)) {
            const b2Polygon polygon = b2MakeOffsetBox(halfWidth, halfHeight, center, b2Rot_identity);
            _shape = b2CreatePolygonShape(_body, &_definition, &polygon);
        }
    }

}  // namespace BECore
