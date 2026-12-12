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

        [[nodiscard]] bool operator==(const PhysicsJointFrames3D& other) const {
            return pointA == other.pointA && pointB == other.pointB && axis == other.axis;
        }
    };

    /**
     * @brief The constraint of @p values between two bodies, not yet in a system; null for a kind that has none
     *
     * @p reference is the turn of @p bodyB against @p bodyA (`qA^-1 qB`) that the joint counts as none, whatever the two are turned by now.
     */
    [[nodiscard]] JPH::Ref<JPH::TwoBodyConstraint> MakePhysicsConstraint3D(const PhysicsJointValues& values, const PhysicsJointFrames3D& frames, const JPH::Quat& reference, JPH::Body& bodyA,
                                                                           JPH::Body& bodyB);

}  // namespace BECore
