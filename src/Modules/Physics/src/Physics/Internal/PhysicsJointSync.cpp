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

        void FillBase(b2JointDef& base, const PhysicsJointRecord& record, b2BodyId bodyA, b2BodyId bodyB, b2Vec2 anchorA, b2Vec2 anchorB) {
            base.bodyIdA = bodyA;
            base.bodyIdB = bodyB;
            base.localFrameA = {anchorA, b2Rot_identity};
            base.localFrameB = {anchorB, record.reference};
            base.collideConnected = record.component->CollidesConnected();
        }

        void MakeJoint(PhysicsWorld2DState& state, PhysicsJointRecord& record, b2BodyId bodyA, b2BodyId bodyB, b2Vec2 anchorA, b2Vec2 anchorB) {
            // How the two are turned against each other now is the zero of the joint
            record.reference = b2InvMulRot(b2Body_GetRotation(bodyB), b2Body_GetRotation(bodyA));
            const PhysicsJointValues& values = record.values;
            switch (values.kind) {
                case PhysicsJointKind::Revolute: {
                    b2RevoluteJointDef definition = b2DefaultRevoluteJointDef();
                    FillBase(definition.base, record, bodyA, bodyB, anchorA, anchorB);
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
            if (record.stale) {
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
