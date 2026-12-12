#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Math/Quat.h>
#include <Jolt/Math/Vec3.h>
#include <Jolt/Physics/Constraints/TwoBodyConstraint.h>
// clang-format on
#include <Physics/Internal/PhysicsJointBuilder.h>

/**
 * @file PhysicsJointConstraints3D.h
 * @brief The Jolt constraint of each kind of joint
 */

namespace BECore {

    /// Where a constraint holds its two bodies. Compared from step to step: a constraint takes these as it is made, so a difference makes it anew
    struct PhysicsJointFrames3D {
        JPH::Vec3 pointA = JPH::Vec3::sZero();  // from the centre of mass of body A, in its space, in metres
        JPH::Vec3 pointB = JPH::Vec3::sZero();  // the same of body B
        JPH::Vec3 axis = JPH::Vec3::sZero();    // of a hinge or a slider, a unit vector in the space of body A; zero for a joint with none
        // Jolt asks a limit to hold the zero of the constraint, so the constraint of a hinge or a slider counts from the middle of its range
        float mid = 0.0f;        // that middle, from the zero of the joint: radians or metres
        float halfRange = 0.0f;  // the limit to each side of it

        [[nodiscard]] bool operator==(const PhysicsJointFrames3D& other) const {
            return pointA == other.pointA && pointB == other.pointB && axis == other.axis && mid == other.mid && halfRange == other.halfRange;
        }
    };

    /// Sets the `mid` and `halfRange` of @p frames to the limit of @p values; a hinge or a slider with its limit off has the widest ones
    void SetPhysicsJointRange3D(PhysicsJointFrames3D& frames, const PhysicsJointValues& values);

    /**
     * @brief The constraint of @p values between two bodies, not yet in a system; null for a kind that has none
     *
     * @p reference is the turn of @p bodyB against @p bodyA (`qA^-1 qB`) that the joint counts as none, whatever the two are turned by now.
     */
    [[nodiscard]] JPH::Ref<JPH::TwoBodyConstraint> MakePhysicsConstraint3D(const PhysicsJointValues& values, const PhysicsJointFrames3D& frames, const JPH::Quat& reference, JPH::Body& bodyA,
                                                                           JPH::Body& bodyB);

    /**
     * @brief Gives a live constraint what @p values drive it with, keeping its warm start; @p mid is that of the frames it was made of
     *
     * Jolt has one motor a constraint: with the motor and the spring both enabled the motor drives and the spring is not read.
     */
    void DrivePhysicsConstraint3D(JPH::TwoBodyConstraint& constraint, const PhysicsJointValues& values, float mid);

}  // namespace BECore
