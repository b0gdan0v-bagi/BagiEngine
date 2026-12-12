#include "PhysicsJointConstraints3D.h"

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
// clang-format on

namespace BECore {

    namespace {

        // Every frame of body B is that of body A seen through the reference, so the constraint counts from there and not from how the bodies stand now

        JPH::Ref<JPH::TwoBodyConstraint> MakeWeld(const PhysicsJointFrames3D& frames, const JPH::Quat& toB, JPH::Body& bodyA, JPH::Body& bodyB) {
            JPH::FixedConstraintSettings settings;
            settings.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
            settings.mPoint1 = frames.pointA;
            settings.mPoint2 = frames.pointB;
            settings.mAxisX2 = toB * settings.mAxisX1;
            settings.mAxisY2 = toB * settings.mAxisY1;
            return settings.Create(bodyA, bodyB);
        }

        JPH::Ref<JPH::TwoBodyConstraint> MakeHinge(const PhysicsJointFrames3D& frames, const JPH::Quat& toB, JPH::Body& bodyA, JPH::Body& bodyB) {
            JPH::HingeConstraintSettings settings;
            settings.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
            settings.mPoint1 = frames.pointA;
            settings.mPoint2 = frames.pointB;
            settings.mHingeAxis1 = frames.axis;
            settings.mNormalAxis1 = frames.axis.GetNormalizedPerpendicular();
            settings.mHingeAxis2 = toB * settings.mHingeAxis1;
            settings.mNormalAxis2 = toB * settings.mNormalAxis1;
            return settings.Create(bodyA, bodyB);
        }

    }  // namespace

    JPH::Ref<JPH::TwoBodyConstraint> MakePhysicsConstraint3D(const PhysicsJointValues& values, const PhysicsJointFrames3D& frames, const JPH::Quat& reference, JPH::Body& bodyA, JPH::Body& bodyB) {
        const JPH::Quat toB = reference.Conjugated();
        switch (values.kind) {
            case PhysicsJointKind::Revolute:
                return MakeHinge(frames, toB, bodyA, bodyB);
            case PhysicsJointKind::Weld:
                return MakeWeld(frames, toB, bodyA, bodyB);
            case PhysicsJointKind::Prismatic:
            case PhysicsJointKind::Distance:
                break;
        }
        return nullptr;
    }

}  // namespace BECore
