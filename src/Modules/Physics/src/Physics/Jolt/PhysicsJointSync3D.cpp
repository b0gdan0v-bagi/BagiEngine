#include "PhysicsJointSync3D.h"

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Body/BodyInterface.h>
// clang-format on
#include <BECore/Scene/SceneNode.h>
#include <Physics/Components/JointComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Jolt/PhysicsContacts3D.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>
#include <box2d/constants.h>
#include <cmath>

namespace BECore {

    namespace {

        /// The body @p id names while it is part of the simulation; null for one that is gone or switched off
        JPH::Body* FindAddedBody(PhysicsWorld3DState& state, const JPH::BodyID& id) {
            JPH::Body* const body = id.IsInvalid() ? nullptr : state.world.GetSystem().GetBodyLockInterfaceNoLock().TryGetBody(id);
            return body != nullptr && body->IsInBroadPhase() ? body : nullptr;
        }

        void Wake(PhysicsWorld3DState& state, const JPH::BodyID& id) {
            const JPH::Body* const body = FindAddedBody(state, id);
            if (body != nullptr && !body->IsStatic()) {
                state.world.GetSystem().GetBodyInterfaceNoLock().ActivateBody(id);
            }
        }

        void WakeJoined(PhysicsWorld3DState& state, const PhysicsJointRecord3D& record) {
            Wake(state, record.bodyA);
            Wake(state, record.bodyB);
        }

        /// No joint at this step: because of @p refusal, which is logged as it appears, or None where the fault is not the joint's
        void Withhold(PhysicsWorld3DState& state, PhysicsJointRecord3D& record, PhysicsJointRefusal refusal) {
            DropPhysicsJoint3D(state, record);
            if (refusal != record.refused && refusal != PhysicsJointRefusal::None) {
                ComponentProblems problems;
                ReportPhysicsJointRefusal(refusal, *record.component, problems);
                LogPhysicsProblems(*record.component, problems);
            }
            record.refused = refusal;
        }

        /// Takes the written fields into the values of @p record
        void CheckValues(PhysicsJointRecord3D& record, float unitsPerMeter) {
            ComponentProblems problems;
            PhysicsJointBuilder builder(unitsPerMeter, problems, PhysicsWorldKind::ThreeD);
            record.component->BuildJoint(builder);
            record.values = builder.GetValues();
            record.stale = false;
            // A game may write a motor speed at every step, so this is said only as it appears
            const bool springIgnored = record.values.IgnoresSpringIn3D();
            if (springIgnored && !record.springIgnored) {
                ReportIgnoredJointSpring3D(problems);
            }
            record.springIgnored = springIgnored;
            LogPhysicsProblems(*record.component, problems);
        }

        /// True when a live constraint is driven the same by both; what else differs shows in its frames
        bool IsSameDrive(const PhysicsJointValues& left, const PhysicsJointValues& right) {
            return left.enableMotor == right.enableMotor && left.motorSpeed == right.motorSpeed && left.maxEffort == right.maxEffort && left.enableSpring == right.enableSpring &&
                   left.hertz == right.hertz && left.dampingRatio == right.dampingRatio && left.target == right.target && left.angularHertz == right.angularHertz &&
                   left.angularDampingRatio == right.angularDampingRatio && left.length == right.length && left.lower == right.lower && left.upper == right.upper;
        }

        /// The length a distance joint holds its anchors at
        float RestLength(const PhysicsJointRecord3D& record) {
            return record.values.length > 0.0f ? record.values.length : record.measuredLength;
        }

        /// The unit vector along the axis of a hinge or a slider, whose values are not `badAxis`; zero for a kind that has no axis
        JPH::Vec3 UnitAxis(const PhysicsJointValues& values) {
            if (values.kind != PhysicsJointKind::Revolute && values.kind != PhysicsJointKind::Prismatic) {
                return JPH::Vec3::sZero();
            }
            // Divided by its own size first, since the square of a very long or short axis is no float
            const JPH::Vec3 axis = ToJolt(values.direction);
            const JPH::Vec3 size = axis.Abs();
            return (axis / size[size.GetHighestComponentIndex()]).Normalized();
        }

        void Sync(PhysicsWorld3DState& state, PhysicsJointRecord3D& record) {
            const JointComponent& component = *record.component;
            if (!component.IsEnabled()) {
                DropPhysicsJoint3D(state, record);
                return;
            }
            const PhysicsJointTargets& targets = record.targets;
            const PhysicsJointRefusal missed = targets.refusalA != PhysicsJointRefusal::None ? targets.refusalA : targets.refusalB;
            if (missed != PhysicsJointRefusal::None) {
                Withhold(state, record, missed);
                return;
            }
            const PhysicsBodyRecord3D& bodyA = state.bodies.Get(*targets.bodyA);
            const PhysicsBodyRecord3D& bodyB = state.bodies.Get(*targets.bodyB);
            JPH::Body* const joltA = FindAddedBody(state, bodyA.body);
            JPH::Body* const joltB = FindAddedBody(state, bodyB.body);
            // What keeps a body out of the world is said of the body
            if (joltA == nullptr || joltB == nullptr) {
                Withhold(state, record, PhysicsJointRefusal::None);
                return;
            }
            bool driveChanged = false;
            if (record.stale) {
                const PhysicsJointValues before = record.values;
                CheckValues(record, state.built.unitsPerMeter);
                driveChanged = !IsSameDrive(before, record.values);
            }
            if (record.values.badAxis) {
                Withhold(state, record, PhysicsJointRefusal::BadAxis);
                return;
            }
            const Optional<JPH::Vec3> anchorA = PlaceJointAnchor3D(bodyA.component->GetNode(), bodyA.seen.above, component.GetAnchorA(), state.built.unitsPerMeter);
            const Optional<JPH::Vec3> anchorB = PlaceJointAnchor3D(bodyB.component->GetNode(), bodyB.seen.above, component.GetAnchorB(), state.built.unitsPerMeter);
            if (!anchorA || !anchorB) {
                Withhold(state, record, !anchorA ? PhysicsJointRefusal::BadAnchorA : PhysicsJointRefusal::BadAnchorB);
                return;
            }
            record.refused = PhysicsJointRefusal::None;
            const bool collides = component.CollidesConnected();
            if (record.bodyA != bodyA.body || record.bodyB != bodyB.body) {
                DropPhysicsJoint3D(state, record);
                // How the two are turned against each other now is the zero of the joint
                record.bodyA = bodyA.body;
                record.bodyB = bodyB.body;
                record.reference = (joltA->GetRotation().Conjugated() * joltB->GetRotation()).Normalized();
                // And how far apart the anchors are is the length of a distance joint that was given none, no shorter than a written one can be
                const JPH::Vec3 between = JPH::Vec3(joltB->GetPosition() - joltA->GetPosition()) + joltB->GetRotation() * *anchorB - joltA->GetRotation() * *anchorA;
                record.measuredLength = eastl::clamp(between.Length(), B2_LINEAR_SLOP, PhysicsLimits::kMaxMetres);
            }
            // Asked at every step, since a write of an anchor, a scale or a shape (which moves the centre of mass) tells the constraint nothing
            PhysicsJointFrames3D frames{*anchorA - joltA->GetShape()->GetCenterOfMass(), *anchorB - joltB->GetShape()->GetCenterOfMass(), UnitAxis(record.values)};
            SetPhysicsJointShape3D(frames, record.values);
            if (!record.made || !(*record.made == frames)) {
                DropPhysicsJoint3D(state, record);
                MakePhysicsConstraints3D(record.constraints, record.values, frames, record.reference, *joltA, *joltB);
                DrivePhysicsConstraints3D(record.constraints, record.values, frames.mid, RestLength(record));
                for (const JPH::Ref<JPH::TwoBodyConstraint>& constraint : record.constraints.parts) {
                    if (constraint != nullptr) {
                        state.world.GetSystem().AddConstraint(constraint);
                    }
                }
                record.made = frames;
                record.collides = collides;
                state.jointFilterStale = true;
                WakeJoined(state, record);
                return;
            }
            if (driveChanged) {
                DrivePhysicsConstraints3D(record.constraints, record.values, frames.mid, RestLength(record));
            }
            const bool collisionChanged = collides != record.collides;
            if (collisionChanged) {
                record.collides = collides;
                state.jointFilterStale = true;
            }
            // Of a body that was moved or reshaped from outside: waking what touches it does not reach what hangs on it
            if (driveChanged || collisionChanged || bodyA.wake || bodyB.wake) {
                WakeJoined(state, record);
            }
        }

        /// Gives the filter the pairs that are not to collide now, and their bodies the group it asks them by
        void GatherExcludedPairs(PhysicsWorld3DState& state) {
            JPH::BodyInterface& bodies = state.world.GetSystem().GetBodyInterfaceNoLock();
            state.jointFilter.Clear();
            for (const PhysicsJointRecord3D& record : state.joints.GetAll()) {
                // One joint that keeps the two apart is enough, whatever another of the same pair says
                if (record.made && !record.collides) {
                    state.jointFilter.Exclude(record.bodyA, record.bodyB);
                    bodies.SetCollisionGroup(record.bodyA, state.jointFilter.GroupOf(record.bodyA));
                    bodies.SetCollisionGroup(record.bodyB, state.jointFilter.GroupOf(record.bodyB));
                }
            }
            state.jointFilter.Sort();
            state.jointFilterStale = false;
            KeepExcludedPhysicsPairs(state);
        }

    }  // namespace

    Optional<JPH::Vec3> PlaceJointAnchor3D(const SceneNode& bodyNode, const PhysicsFrame3D& aboveBody, const Vec3& anchor, float unitsPerMeter) {
        const Optional<ColliderPlacement3D> placement = PlaceCollider3D(bodyNode, aboveBody, bodyNode, anchor, unitsPerMeter);
        if (!placement) {
            return {};
        }
        const JPH::Vec3 point = placement->Centre();
        // Written so that a number that is not one fails the test
        if (!(std::abs(point.GetX()) <= PhysicsLimits::kMaxMetres && std::abs(point.GetY()) <= PhysicsLimits::kMaxMetres && std::abs(point.GetZ()) <= PhysicsLimits::kMaxMetres)) {
            return {};
        }
        return point;
    }

    void DropPhysicsJoint3D(PhysicsWorld3DState& state, PhysicsJointRecord3D& record) {
        if (!record.made) {
            return;
        }
        for (JPH::Ref<JPH::TwoBodyConstraint>& constraint : record.constraints.parts) {
            if (constraint != nullptr) {
                state.world.GetSystem().RemoveConstraint(constraint);
                constraint = nullptr;
            }
        }
        record.made.reset();
        state.jointFilterStale = true;
        WakeJoined(state, record);
    }

    void DropPhysicsJointsOf3D(PhysicsWorld3DState& state, const JPH::BodyID& body) {
        for (PhysicsJointRecord3D& record : state.joints.GetAll()) {
            if (record.bodyA == body || record.bodyB == body) {
                DropPhysicsJoint3D(state, record);
            }
        }
    }

    void SyncPhysicsJoints3D(PhysicsWorld3DState& state) {
        for (PhysicsJointRecord3D& record : state.joints.GetAll()) {
            Sync(state, record);
        }
        if (state.jointFilterStale) {
            GatherExcludedPairs(state);
        }
    }

}  // namespace BECore
