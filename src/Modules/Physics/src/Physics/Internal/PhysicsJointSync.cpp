#include "PhysicsJointSync.h"

#include <BECore/Scene/SceneNode.h>
#include <Physics/Components/JointComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <box2d/box2d.h>

namespace BECore {

    namespace {

        /// No joint at this step: because of @p refusal, which is logged as it appears, or None where the fault is not the joint's
        void Withhold(PhysicsJointRecord& record, PhysicsJointRefusal refusal) {
            DestroyPhysicsJoint(record);
            if (refusal != record.refused && refusal != PhysicsJointRefusal::None) {
                ComponentProblems problems;
                ReportPhysicsJointRefusal(refusal, *record.component, problems);
                LogPhysicsProblems(*record.component, problems);
            }
            record.refused = refusal;
        }

        void CheckValues(PhysicsJointRecord& record, float unitsPerMeter) {
            ComponentProblems problems;
            PhysicsJointBuilder builder(unitsPerMeter, problems);
            record.component->BuildJoint(builder);
            record.values = builder.GetValues();
            record.stale = false;
            LogPhysicsProblems(*record.component, problems);
        }

        /// Where a joint holds its two bodies
        struct JointPlacement {
            b2Vec2 anchorA;
            b2Vec2 anchorB;
            b2Rot axis;  // PlaceJointAxis()
        };

        /// The frames of a joint in its two bodies
        struct JointFrames {
            b2Transform a;
            b2Transform b;
        };

        JointFrames MakeFrames(const PhysicsJointRecord& record, const JointPlacement& placement) {
            return {{placement.anchorA, placement.axis}, {placement.anchorB, b2MulRot(record.reference, placement.axis)}};
        }

        bool IsSame(const b2Transform& left, const b2Transform& right) {
            return left.p.x == right.p.x && left.p.y == right.p.y && left.q.c == right.q.c && left.q.s == right.q.s;
        }

        /// Gives the joint of @p record those of @p frames it does not hold yet; true when there were any
        bool MoveFrames(const PhysicsJointRecord& record, const JointFrames& frames) {
            bool moved = false;
            if (!IsSame(b2Joint_GetLocalFrameA(record.joint), frames.a)) {
                b2Joint_SetLocalFrameA(record.joint, frames.a);
                moved = true;
            }
            if (!IsSame(b2Joint_GetLocalFrameB(record.joint), frames.b)) {
                b2Joint_SetLocalFrameB(record.joint, frames.b);
                moved = true;
            }
            return moved;
        }

        /// The length a distance joint holds its anchors at
        float RestLength(const PhysicsJointRecord& record) {
            return record.values.length > 0.0f ? record.values.length : record.measuredLength;
        }

        /// Calls @p set when the joint holds another value than @p wanted; true when it did
        template <typename Value>
        bool Give(b2JointId joint, Value held, Value wanted, void (*set)(b2JointId, Value)) {
            if (held == wanted) {
                return false;
            }
            set(joint, wanted);
            return true;
        }

        bool GiveLimits(b2JointId joint, float heldLower, float heldUpper, const PhysicsJointValues& values, void (*set)(b2JointId, float, float)) {
            if (heldLower == values.lower && heldUpper == values.upper) {
                return false;
            }
            set(joint, values.lower, values.upper);
            return true;
        }

        bool ApplyRevolute(b2JointId joint, const PhysicsJointValues& values) {
            bool changed = Give(joint, b2RevoluteJoint_IsLimitEnabled(joint), values.enableLimit, b2RevoluteJoint_EnableLimit);
            changed |= GiveLimits(joint, b2RevoluteJoint_GetLowerLimit(joint), b2RevoluteJoint_GetUpperLimit(joint), values, b2RevoluteJoint_SetLimits);
            changed |= Give(joint, b2RevoluteJoint_IsMotorEnabled(joint), values.enableMotor, b2RevoluteJoint_EnableMotor);
            changed |= Give(joint, b2RevoluteJoint_GetTargetMotorSpeed(joint), values.motorSpeed, b2RevoluteJoint_SetTargetMotorSpeed);
            changed |= Give(joint, b2RevoluteJoint_GetMaxMotorTorque(joint), values.maxEffort, b2RevoluteJoint_SetMaxMotorTorque);
            changed |= Give(joint, b2RevoluteJoint_IsSpringEnabled(joint), values.enableSpring, b2RevoluteJoint_EnableSpring);
            changed |= Give(joint, b2RevoluteJoint_GetSpringHertz(joint), values.hertz, b2RevoluteJoint_SetSpringHertz);
            changed |= Give(joint, b2RevoluteJoint_GetSpringDampingRatio(joint), values.dampingRatio, b2RevoluteJoint_SetSpringDampingRatio);
            changed |= Give(joint, b2RevoluteJoint_GetTargetAngle(joint), values.target, b2RevoluteJoint_SetTargetAngle);
            return changed;
        }

        bool ApplyPrismatic(b2JointId joint, const PhysicsJointValues& values) {
            bool changed = Give(joint, b2PrismaticJoint_IsLimitEnabled(joint), values.enableLimit, b2PrismaticJoint_EnableLimit);
            changed |= GiveLimits(joint, b2PrismaticJoint_GetLowerLimit(joint), b2PrismaticJoint_GetUpperLimit(joint), values, b2PrismaticJoint_SetLimits);
            changed |= Give(joint, b2PrismaticJoint_IsMotorEnabled(joint), values.enableMotor, b2PrismaticJoint_EnableMotor);
            changed |= Give(joint, b2PrismaticJoint_GetTargetMotorSpeed(joint), values.motorSpeed, b2PrismaticJoint_SetTargetMotorSpeed);
            changed |= Give(joint, b2PrismaticJoint_GetMaxMotorForce(joint), values.maxEffort, b2PrismaticJoint_SetMaxMotorForce);
            changed |= Give(joint, b2PrismaticJoint_IsSpringEnabled(joint), values.enableSpring, b2PrismaticJoint_EnableSpring);
            changed |= Give(joint, b2PrismaticJoint_GetSpringHertz(joint), values.hertz, b2PrismaticJoint_SetSpringHertz);
            changed |= Give(joint, b2PrismaticJoint_GetSpringDampingRatio(joint), values.dampingRatio, b2PrismaticJoint_SetSpringDampingRatio);
            changed |= Give(joint, b2PrismaticJoint_GetTargetTranslation(joint), values.target, b2PrismaticJoint_SetTargetTranslation);
            return changed;
        }

        bool ApplyDistance(b2JointId joint, const PhysicsJointValues& values, float restLength) {
            bool changed = Give(joint, b2DistanceJoint_GetRestLength(joint), restLength, b2DistanceJoint_SetRestLength);
            changed |= Give(joint, b2DistanceJoint_IsLimitEnabled(joint), values.enableLimit, b2DistanceJoint_EnableLimit);
            changed |= GiveLimits(joint, b2DistanceJoint_GetLowerLimit(joint), b2DistanceJoint_GetUpperLimit(joint), values, b2DistanceJoint_SetLimits);
            changed |= Give(joint, b2DistanceJoint_IsMotorEnabled(joint), values.enableMotor, b2DistanceJoint_EnableMotor);
            changed |= Give(joint, b2DistanceJoint_GetTargetMotorSpeed(joint), values.motorSpeed, b2DistanceJoint_SetTargetMotorSpeed);
            changed |= Give(joint, b2DistanceJoint_GetMaxMotorForce(joint), values.maxEffort, b2DistanceJoint_SetMaxMotorForce);
            changed |= Give(joint, b2DistanceJoint_IsSpringEnabled(joint), values.enableSpring, b2DistanceJoint_EnableSpring);
            changed |= Give(joint, b2DistanceJoint_GetSpringHertz(joint), values.hertz, b2DistanceJoint_SetSpringHertz);
            changed |= Give(joint, b2DistanceJoint_GetSpringDampingRatio(joint), values.dampingRatio, b2DistanceJoint_SetSpringDampingRatio);
            return changed;
        }

        bool ApplyWeld(b2JointId joint, const PhysicsJointValues& values) {
            bool changed = Give(joint, b2WeldJoint_GetLinearHertz(joint), values.hertz, b2WeldJoint_SetLinearHertz);
            changed |= Give(joint, b2WeldJoint_GetLinearDampingRatio(joint), values.dampingRatio, b2WeldJoint_SetLinearDampingRatio);
            changed |= Give(joint, b2WeldJoint_GetAngularHertz(joint), values.angularHertz, b2WeldJoint_SetAngularHertz);
            changed |= Give(joint, b2WeldJoint_GetAngularDampingRatio(joint), values.angularDampingRatio, b2WeldJoint_SetAngularDampingRatio);
            return changed;
        }

        /**
         * @brief Gives the joint of @p record those of its checked numbers it does not hold yet; true when there were any
         *
         * Only what differs, since a setter of Box2D may throw away the impulses the solver starts the next step with.
         */
        bool ApplyValues(const PhysicsJointRecord& record) {
            const b2JointId joint = record.joint;
            const PhysicsJointValues& values = record.values;
            bool changed = Give(joint, b2Joint_GetCollideConnected(joint), record.component->CollidesConnected(), b2Joint_SetCollideConnected);
            switch (values.kind) {
                case PhysicsJointKind::Revolute:
                    changed |= ApplyRevolute(joint, values);
                    break;
                case PhysicsJointKind::Prismatic:
                    changed |= ApplyPrismatic(joint, values);
                    break;
                case PhysicsJointKind::Distance:
                    changed |= ApplyDistance(joint, values, RestLength(record));
                    break;
                case PhysicsJointKind::Weld:
                    changed |= ApplyWeld(joint, values);
                    break;
            }
            return changed;
        }

        void FillBase(b2JointDef& base, const PhysicsJointRecord& record, b2BodyId bodyA, b2BodyId bodyB, const JointFrames& frames) {
            base.bodyIdA = bodyA;
            base.bodyIdB = bodyB;
            base.localFrameA = frames.a;
            base.localFrameB = frames.b;
            base.collideConnected = record.component->CollidesConnected();
        }

        /// How the two are turned against each other now is the zero of the joint, and how far apart the anchors are the length of one that was given none
        void Measure(PhysicsJointRecord& record, b2BodyId bodyA, b2BodyId bodyB, const JointPlacement& placement) {
            record.bodyA = bodyA;
            record.bodyB = bodyB;
            record.reference = b2InvMulRot(b2Body_GetRotation(bodyB), b2Body_GetRotation(bodyA));
            const float apart = b2Length(b2SubPos(b2Body_GetWorldPoint(bodyB, placement.anchorB), b2Body_GetWorldPoint(bodyA, placement.anchorA)));
            record.measuredLength = eastl::clamp(apart, B2_LINEAR_SLOP, PhysicsLimits::kMaxMetres);
        }

        void MakeJoint(PhysicsWorld2DState& state, PhysicsJointRecord& record, b2BodyId bodyA, b2BodyId bodyB, const JointPlacement& placement) {
            const JointFrames frames = MakeFrames(record, placement);
            const PhysicsJointValues& values = record.values;
            switch (values.kind) {
                case PhysicsJointKind::Revolute: {
                    b2RevoluteJointDef definition = b2DefaultRevoluteJointDef();
                    FillBase(definition.base, record, bodyA, bodyB, frames);
                    definition.enableLimit = values.enableLimit;
                    definition.lowerAngle = values.lower;
                    definition.upperAngle = values.upper;
                    definition.enableMotor = values.enableMotor;
                    definition.motorSpeed = values.motorSpeed;
                    definition.maxMotorTorque = values.maxEffort;
                    definition.enableSpring = values.enableSpring;
                    definition.hertz = values.hertz;
                    definition.dampingRatio = values.dampingRatio;
                    definition.targetAngle = values.target;
                    record.joint = b2CreateRevoluteJoint(state.world, &definition);
                    break;
                }
                case PhysicsJointKind::Prismatic: {
                    b2PrismaticJointDef definition = b2DefaultPrismaticJointDef();
                    FillBase(definition.base, record, bodyA, bodyB, frames);
                    definition.enableLimit = values.enableLimit;
                    definition.lowerTranslation = values.lower;
                    definition.upperTranslation = values.upper;
                    definition.enableMotor = values.enableMotor;
                    definition.motorSpeed = values.motorSpeed;
                    definition.maxMotorForce = values.maxEffort;
                    definition.enableSpring = values.enableSpring;
                    definition.hertz = values.hertz;
                    definition.dampingRatio = values.dampingRatio;
                    definition.targetTranslation = values.target;
                    record.joint = b2CreatePrismaticJoint(state.world, &definition);
                    break;
                }
                case PhysicsJointKind::Distance: {
                    b2DistanceJointDef definition = b2DefaultDistanceJointDef();
                    FillBase(definition.base, record, bodyA, bodyB, frames);
                    definition.length = RestLength(record);
                    definition.enableLimit = values.enableLimit;
                    definition.minLength = values.lower;
                    definition.maxLength = values.upper;
                    definition.enableMotor = values.enableMotor;
                    definition.motorSpeed = values.motorSpeed;
                    definition.maxMotorForce = values.maxEffort;
                    definition.enableSpring = values.enableSpring;
                    definition.hertz = values.hertz;
                    definition.dampingRatio = values.dampingRatio;
                    record.joint = b2CreateDistanceJoint(state.world, &definition);
                    break;
                }
                case PhysicsJointKind::Weld: {
                    b2WeldJointDef definition = b2DefaultWeldJointDef();
                    FillBase(definition.base, record, bodyA, bodyB, frames);
                    definition.linearHertz = values.hertz;
                    definition.linearDampingRatio = values.dampingRatio;
                    definition.angularHertz = values.angularHertz;
                    definition.angularDampingRatio = values.angularDampingRatio;
                    record.joint = b2CreateWeldJoint(state.world, &definition);
                    break;
                }
            }
            b2Joint_WakeBodies(record.joint);
        }

        void Sync(PhysicsWorld2DState& state, PhysicsJointRecord& record) {
            const JointComponent& component = *record.component;
            if (!component.IsEnabled()) {
                DestroyPhysicsJoint(record);
                return;
            }
            const PhysicsJointTargets& targets = record.targets;
            const PhysicsJointRefusal missed = targets.refusalA != PhysicsJointRefusal::None ? targets.refusalA : targets.refusalB;
            if (missed != PhysicsJointRefusal::None) {
                Withhold(record, missed);
                return;
            }
            const PhysicsBodyRecord& bodyA = state.bodies.Get(*targets.bodyA);
            const PhysicsBodyRecord& bodyB = state.bodies.Get(*targets.bodyB);
            // What keeps a body out of the world is said of the body
            if (!b2Body_IsValid(bodyA.body) || !b2Body_IsValid(bodyB.body)) {
                Withhold(record, PhysicsJointRefusal::None);
                return;
            }
            const bool written = record.stale;
            if (written) {
                CheckValues(record, state.unitsPerMeter);
            }
            const Optional<b2Rot> axis = PlaceJointAxis(targets.bodyA->GetNode(), bodyA.seen.above, record.values);
            if (!axis) {
                Withhold(record, PhysicsJointRefusal::BadAxis);
                return;
            }
            const Optional<b2Vec2> anchorA = PlaceJointAnchor(targets.bodyA->GetNode(), bodyA.seen.above, component.GetAnchorA(), state.unitsPerMeter);
            const Optional<b2Vec2> anchorB = PlaceJointAnchor(targets.bodyB->GetNode(), bodyB.seen.above, component.GetAnchorB(), state.unitsPerMeter);
            if (!anchorA || !anchorB) {
                Withhold(record, !anchorA ? PhysicsJointRefusal::BadAnchorA : PhysicsJointRefusal::BadAnchorB);
                return;
            }
            record.refused = PhysicsJointRefusal::None;
            const JointPlacement placement{*anchorA, *anchorB, *axis};
            if (!B2_ID_EQUALS(record.bodyA, bodyA.body) || !B2_ID_EQUALS(record.bodyB, bodyB.body)) {
                DestroyPhysicsJoint(record);
                Measure(record, bodyA.body, bodyB.body, placement);
            }
            if (!b2Joint_IsValid(record.joint)) {
                MakeJoint(state, record, bodyA.body, bodyB.body, placement);
                return;
            }
            // The anchors and the axis are asked of the nodes at every step, since a write of a box or a scale tells the joint nothing
            bool changed = MoveFrames(record, MakeFrames(record, placement));
            if (written) {
                changed |= ApplyValues(record);
            }
            // Of a body that was moved or reshaped from outside: waking what touches it does not reach what hangs on it
            if (changed || bodyA.wake || bodyB.wake) {
                b2Joint_WakeBodies(record.joint);
            }
        }

    }  // namespace

    void DestroyPhysicsJoint(PhysicsJointRecord& record) {
        if (b2Joint_IsValid(record.joint)) {
            // Box2D looks for the pairs a joint kept apart only when it is told to
            b2Joint_SetCollideConnected(record.joint, true);
            b2DestroyJoint(record.joint);
        }
        record.joint = b2_nullJointId;
    }

    void SyncPhysicsJoints(PhysicsWorld2DState& state) {
        for (PhysicsJointRecord& record : state.joints.GetAll()) {
            Sync(state, record);
        }
    }

}  // namespace BECore
