#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Math/Ray3.h>
#include <BECore/Math/Vec2.h>
#include <cmath>
#include <limits>
#include <numbers>

namespace BECore {

    /// A perspective camera, set as a position, a point to look at and the world's up (not an orientation). Right-handed, Y up (`Math/CLAUDE.md`).
    struct Camera3D {
        static constexpr float kDefaultFovYRadians = std::numbers::pi_v<float> / 3.0f;
        static constexpr float kDefaultNearPlane = 0.1f;
        static constexpr float kDefaultFarPlane = 100.0f;

        Vec3 position{0.0f, 0.0f, 5.0f};
        Vec3 target{0.0f, 0.0f, 0.0f};
        Vec3 up{0.0f, 1.0f, 0.0f};  ///< must not be parallel to the view direction
        float fovYRadians = kDefaultFovYRadians;
        float nearPlane = kDefaultNearPlane;
        float farPlane = kDefaultFarPlane;

        /// World to view space
        [[nodiscard]] Mat4 ViewMatrix() const {
            return Mat4::LookAt(position, target, up);
        }

        /// View to clip space for a target of @p aspect (width over height): depth 0 to 1, Y up
        [[nodiscard]] Mat4 ProjectionMatrix(float aspect) const {
            return Mat4::Perspective(fovYRadians, aspect, nearPlane, farPlane);
        }

        /// The share of the picture's height that the diameter of a sphere covers at its distance from the camera, whichever way the camera looks;
        /// the largest float with the camera inside the sphere
        [[nodiscard]] float ScreenSize(const Vec3& center, float radius) const {
            const float distance = (center - position).Length();
            if (distance <= radius) {
                return std::numeric_limits<float>::max();
            }
            return radius / (distance * std::tan(fovYRadians * 0.5f));
        }

        /// The ray from the camera through the point @p ndc of its picture (x and y from -1 to 1, Y up) on a target of @p aspect. Its parameter
        /// is the view depth, the measure of the near and the far plane
        [[nodiscard]] Ray3 MakeRay(const Vec2& ndc, float aspect) const {
            // The basis of Mat4::LookAt
            const Vec3 forward = (target - position).Normalized();
            const Vec3 side = Cross(forward, up).Normalized();
            const Vec3 cameraUp = Cross(side, forward);
            const float halfHeight = std::tan(fovYRadians * 0.5f);  // at a depth of 1
            return {position, forward + side * (ndc.x * halfHeight * aspect) + cameraUp * (ndc.y * halfHeight)};
        }
    };

}  // namespace BECore
