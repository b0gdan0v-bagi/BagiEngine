#include "PhysicsJointSync.h"

#include <BECore/Scene/SceneNode.h>
#include <Physics/Components/JointComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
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

        void CheckValues(PhysicsJointRecord& record) {
            ComponentProblems problems;
            PhysicsJointBuilder builder(problems);
            record.component->BuildJoint(builder);
            record.values = builder.GetValues();
            record.stale = false;
            LogPhysicsProblems(*record.component, problems);
        }

        /// The frames of a joint in its two bodies
        struct JointFrames {
            b2Transform a;
            b2Transform b;
        };

        JointFrames MakeFrames(const PhysicsJointRecord& record, b2Vec2 anchorA, b2Vec2 anchorB) {
            return {{anchorA, b2Rot_identity}, {anchorB, record.reference}};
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

        /**
         * @brief Gives the joint of @p record those of its checked numbers it does not hold yet; true when there were any
         *
         * Only what differs, since a setter of Box2D may throw away the impulses the solver starts the next step with.
         */
        bool ApplyValues(const PhysicsJointRecord& record) {
            const b2JointId joint = record.joint;
            const PhysicsJointValues& values = record.values;
            bool changed = false;
            const auto give = [joint, &changed](auto held, auto wanted, auto set) {
                if (held != wanted) {
                    set(joint, wanted);
                    changed = true;
                }
            };
            give(b2Joint_GetCollideConnected(joint), record.component->CollidesConnected(), b2Joint_SetCollideConnected);
            switch (values.kind) {
                case PhysicsJointKind::Revolute:
                    give(b2RevoluteJoint_IsLimitEnabled(joint), values.enableLimit, b2RevoluteJoint_EnableLimit);
                    if (b2RevoluteJoint_GetLowerLimit(joint) != values.lower || b2RevoluteJoint_GetUpperLimit(joint) != values.upper) {
                        b2RevoluteJoint_SetLimits(joint, values.lower, values.upper);
                        changed = true;
                    }
                    give(b2RevoluteJoint_IsMotorEnabled(joint), values.enableMotor, b2RevoluteJoint_EnableMotor);
                    give(b2RevoluteJoint_GetTargetMotorSpeed(joint), values.motorSpeed, b2RevoluteJoint_SetTargetMotorSpeed);
                    give(b2RevoluteJoint_GetMaxMotorTorque(joint), values.maxEffort, b2RevoluteJoint_SetMaxMotorTorque);
                    give(b2RevoluteJoint_IsSpringEnabled(joint), values.enableSpring, b2RevoluteJoint_EnableSpring);
                    give(b2RevoluteJoint_GetSpringHertz(joint), values.hertz, b2RevoluteJoint_SetSpringHertz);
                    give(b2RevoluteJoint_GetSpringDampingRatio(joint), values.dampingRatio, b2RevoluteJoint_SetSpringDampingRatio);
                    give(b2RevoluteJoint_GetTargetAngle(joint), values.target, b2RevoluteJoint_SetTargetAngle);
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

        void MakeJoint(PhysicsWorld2DState& state, PhysicsJointRecord& record, b2BodyId bodyA, b2BodyId bodyB, b2Vec2 anchorA, b2Vec2 anchorB) {
            // How the two are turned against each other now is the zero of the joint
            record.reference = b2InvMulRot(b2Body_GetRotation(bodyB), b2Body_GetRotation(bodyA));
            const JointFrames frames = MakeFrames(record, anchorA, anchorB);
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
                CheckValues(record);
            }
            if (record.values.badAxis) {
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
            if (b2Joint_IsValid(record.joint) && !(B2_ID_EQUALS(b2Joint_GetBodyA(record.joint), bodyA.body) && B2_ID_EQUALS(b2Joint_GetBodyB(record.joint), bodyB.body))) {
                DestroyPhysicsJoint(record);
            }
            if (!b2Joint_IsValid(record.joint)) {
                MakeJoint(state, record, bodyA.body, bodyB.body, *anchorA, *anchorB);
                return;
            }
            // The anchors are asked of the nodes at every step, since a write of a box or a scale tells the joint nothing
            bool changed = MoveFrames(record, MakeFrames(record, *anchorA, *anchorB));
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
