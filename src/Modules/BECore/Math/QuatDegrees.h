#pragma once

#include <BECore/Math/Quat.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Types/Types.h>

namespace BECore {

    // Turns as a person writes them, in degrees. Physics reads what they make, so they are built with `MakeSinCos` and without
    // floating-point contraction: the same bits on every platform.

    /// A turn of @p degrees about @p axis, counter-clockwise looking against the axis (right-handed); a zero axis gives the identity
    [[nodiscard]] Quat QuatFromAxisDegrees(const Vec3& axis, float degrees);

    /// A turn about Z, clockwise on a 2D screen for positive @p degrees: the quaternion that `TransformComponent::SetRotationDegrees` makes
    [[nodiscard]] Quat QuatFromZDegrees(float degrees);

    /// Degrees from outside as a float: none when the number is not finite or past what a float holds
    [[nodiscard]] Optional<float> FiniteDegrees(double degrees);

    /// `QuatFromZDegrees` of `FiniteDegrees`
    [[nodiscard]] Optional<Quat> QuatFromFiniteZDegrees(double degrees);

    /// Three angles in degrees as `Quat::FromEuler` applies them (x pitch, y yaw, z roll)
    [[nodiscard]] Quat QuatFromEulerDegrees(const Vec3& degrees);

    /// The turn @p b and then @p a, of unit length, so that a turn composed again each frame does not drift
    [[nodiscard]] Quat ComposeTurns(const Quat& a, const Quat& b);

}  // namespace BECore
