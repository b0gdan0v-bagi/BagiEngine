#include "SpatialFraming.h"

#include <cmath>

namespace BECore {

    namespace {

        constexpr float kMargin = 1.1f;              // of the distance, so that the thing does not touch the edges
        constexpr float kSmallestRadius = 0.01f;     // of a point, which still needs a distance
        constexpr float kNearShare = 0.5f;           // of the gap between the camera and the sphere
        constexpr float kSmallestNearShare = 0.01f;  // of the radius
        constexpr float kVerticalCosine = 0.999f;
        constexpr float kCornerElevation = 0.75f;

    }  // namespace

    void FramingBounds::Add(const Vec3& point) {
        min = {std::min(min.x, point.x), std::min(min.y, point.y), std::min(min.z, point.z)};
        max = {std::max(max.x, point.x), std::max(max.y, point.y), std::max(max.z, point.z)};
    }

    Vec3 FramingDirection(FramingView view) {
        switch (view) {
            case FramingView::Front:
                return {0.0f, 0.0f, 1.0f};
            case FramingView::Back:
                return {0.0f, 0.0f, -1.0f};
            case FramingView::Left:
                return {-1.0f, 0.0f, 0.0f};
            case FramingView::Right:
                return {1.0f, 0.0f, 0.0f};
            case FramingView::Top:
                return {0.0f, 1.0f, 0.0f};
            default:
                return Vec3{1.0f, kCornerElevation, 1.0f}.Normalized();
        }
    }

    Vec3 FramingUp(const Vec3& direction) {
        return std::abs(direction.y) > kVerticalCosine ? Vec3{0.0f, 0.0f, -1.0f} : Vec3{0.0f, 1.0f, 0.0f};
    }

    Camera3D FrameBounds(const FramingBounds& bounds, const Vec3& direction, float fovYRadians, float aspect, float farPlane) {
        const Vec3 middle = (bounds.min + bounds.max) * 0.5f;
        const float radius = std::max((bounds.max - bounds.min).Length() * 0.5f, kSmallestRadius);
        // The sphere around the box fits the narrower of the two half angles
        const float halfY = fovYRadians * 0.5f;
        const float halfX = std::atan(std::tan(halfY) * aspect);
        const float distance = radius / std::sin(std::min(halfX, halfY)) * kMargin;

        Camera3D camera;
        camera.position = middle + direction * distance;
        camera.target = middle;
        camera.up = FramingUp(direction);
        camera.fovYRadians = fovYRadians;
        camera.nearPlane = std::max((distance - radius) * kNearShare, radius * kSmallestNearShare);
        camera.farPlane = std::max(farPlane, distance + radius * 2.0f);
        return camera;
    }

}  // namespace BECore
