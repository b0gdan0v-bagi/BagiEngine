#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Math/Quat.h>
#include <Jolt/Math/Vec3.h>
#include <Jolt/Physics/Constraints/TwoBodyConstraint.h>
// clang-format on
#include <Physics/Internal/PhysicsJointBuilder.h>
#include <cstdint>

/**
 * @file PhysicsJointConstraints3D.h
 * @brief The Jolt constraints of each kind of joint
 */

namespace BECore {

    /// Which constraints a joint is made of beyond what its kind says, as bits of PhysicsJointFrames3D::parts
    namespace PhysicsJointParts3D {
        inline constexpr uint8_t kRod = 1;           // of a distance joint: it holds its length hard
        inline constexpr uint8_t kSpring = 2;        // of a distance joint: it is pulled to its length
        inline constexpr uint8_t kLimit = 4;         // of a distance joint: it is kept within its two bounds
        inline constexpr uint8_t kMotor = 8;         // of a distance joint
        inline constexpr uint8_t kSoftLinear = 16;   // of a weld: the place gives way
        inline constexpr uint8_t kSoftAngular = 32;  // of a weld: the turn gives way
    }  // namespace PhysicsJointParts3D

    /// Where the constraints of a joint hold its two bodies and which they are. Compared from step to step: constraints take these as they are made, so a
    /// difference makes them anew
    struct PhysicsJointFrames3D {
        JPH::Vec3 pointA = JPH::Vec3::sZero();  // from the centre of mass of body A, in its space, in metres
        JPH::Vec3 pointB = JPH::Vec3::sZero();  // the same of body B
        JPH::Vec3 axis = JPH::Vec3::sZero();    // of a hinge or a slider, a unit vector in the space of body A; zero for a joint with none
        // Jolt asks a limit to hold the zero of the constraint, so the constraint of a hinge or a slider counts from the middle of its range
        float mid = 0.0f;        // that middle, from the zero of the joint: radians or metres
        float halfRange = 0.0f;  // the limit to each side of it
        uint8_t parts = 0;       // PhysicsJointParts3D

        [[nodiscard]] bool operator==(const PhysicsJointFrames3D& other) const {
            return pointA == other.pointA && pointB == other.pointB && axis == other.axis && mid == other.mid && halfRange == other.halfRange && parts == other.parts;
        }
    };

    /// The constraints of one joint. A distance joint has up to all three, by what each does; any other joint has the first alone
    struct PhysicsJointConstraints3D {
        static constexpr size_t kMain = 0;  // the only one, of a distance joint its rod or its spring
        static constexpr size_t kLimit = 1;
        static constexpr size_t kMotor = 2;

        JPH::Ref<JPH::TwoBodyConstraint> parts[3];
    };

    /// Sets the `mid`, `halfRange` and `parts` of @p frames to what @p values ask; a hinge or a slider with its limit off has the widest range
    void SetPhysicsJointShape3D(PhysicsJointFrames3D& frames, const PhysicsJointValues& values);

    /**
     * @brief Puts into @p constraints, which holds none, those of @p values between two bodies, not yet in a system
     *
     * @p reference is the turn of @p bodyB against @p bodyA (`qA^-1 qB`) that the joint counts as none, whatever the two are turned by now.
     */
    void MakePhysicsConstraints3D(PhysicsJointConstraints3D& constraints, const PhysicsJointValues& values, const PhysicsJointFrames3D& frames, const JPH::Quat& reference, JPH::Body& bodyA,
                                  JPH::Body& bodyB);

    /**
     * @brief Gives live constraints what @p values drive them with, keeping their warm start; @p mid is that of the frames they were made of, and
     * @p length the one a distance joint holds
     *
     * Jolt has one motor a constraint: with the motor and the spring of a hinge or a slider both enabled the motor drives and the spring is not read.
     */
    void DrivePhysicsConstraints3D(const PhysicsJointConstraints3D& constraints, const PhysicsJointValues& values, float mid, float length);

}  // namespace BECore
