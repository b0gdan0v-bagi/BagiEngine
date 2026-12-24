#include "PhysicsBodySync.h"

#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Internal/PhysicsContactSync.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <box2d/box2d.h>
#include <cmath>

namespace BECore {

    namespace {

        b2BodyType ToBox2d(RigidBodyType type) {
            switch (type) {
                case RigidBodyType::Static:
                    return b2_staticBody;
                case RigidBodyType::Kinematic:
                    return b2_kinematicBody;
                case RigidBodyType::Dynamic:
                    break;
            }
            return b2_dynamicBody;
        }

        void Report(PhysicsBodyRecord& record, const ComponentProblems& problems) {
            if (!record.reported && !problems.GetAll().empty()) {
                record.reported = true;
                LogPhysicsProblems(*record.component, problems);
            }
        }

        void CreateBody(PhysicsWorld2DState& state, PhysicsBodyRecord& record, const PhysicsBodyInputs& inputs, const b2Transform& pose) {
            const RigidBodyComponent& component = *record.component;
            record.applied = component.GetSettings();
            ComponentProblems problems;
            // `applied` stays the fields: a velocity left by a load is what the body has reached, and no write of a field
            const PhysicsBodyValues values = CheckBodyValues(component.GetStartSettings(), state.unitsPerMeter, problems);
            Report(record, problems);

            b2BodyDef definition = b2DefaultBodyDef();
            definition.type = ToBox2d(record.applied.bodyType);
            definition.position = b2ToPos(pose.p);
            definition.rotation = pose.q;
            definition.linearVelocity = values.linearVelocity;
            definition.angularVelocity = values.angularVelocity;
            definition.linearDamping = values.linearDamping;
            definition.angularDamping = values.angularDamping;
            definition.gravityScale = values.gravityScale;
            definition.motionLocks.angularZ = record.applied.fixedRotation;
            definition.isBullet = record.applied.bullet;
            definition.enableSleep = record.applied.sleepAllowed;
            definition.isEnabled = component.IsEnabled();
            definition.userData = record.component;
            record.body = b2CreateBody(state.world, &definition);
            record.component->DropHeldVelocities();
            record.seen = inputs;
            record.pose = pose;
        }

        void Teleport(PhysicsBodyRecord& record, const b2Transform& pose) {
            // What rested on the body where it was
            b2Body_WakeTouching(record.body);
            b2Body_SetTransform(record.body, b2ToPos(pose.p), pose.q);
            if (b2Body_GetType(record.body) != b2_staticBody) {
                b2Body_SetAwake(record.body, true);
            }
            record.pose = pose;
            record.wake = true;
        }

        /// Gives a kinematic body the velocity that takes it to @p target in the coming step, on top of its own; false where a step cannot go that far
        bool Drive(const PhysicsWorld2DState& state, PhysicsBodyRecord& record, const b2Transform& target, float deltaTime) {
            if (!(deltaTime > 0.0f) || !b2Body_IsEnabled(record.body)) {
                return false;
            }
            const b2Vec2 velocity = b2Body_GetLinearVelocity(record.body);
            const float spin = b2Body_GetAngularVelocity(record.body);
            b2WorldTransform goal;
            goal.p = b2ToPos(b2Add(target.p, b2MulSV(deltaTime, velocity)));
            goal.q = b2IntegrateRotation(target.q, deltaTime * spin);
            const b2WorldTransform now = b2Body_GetTransform(record.body);
            // Box2D caps the speed and the turn of one step, which would leave the body short of its node for good
            const float distance = b2Distance(b2ToVec2(goal.p), b2ToVec2(now.p));
            if (!(distance < b2World_GetMaxLinearSpeed(state.world) * deltaTime && std::abs(b2RelativeAngle(now.q, goal.q)) < B2_MAX_ROTATION)) {
                return false;
            }
            // A sleeping body ignores a target that is only a little away
            b2Body_SetAwake(record.body, true);
            b2Body_SetTargetTransform(record.body, goal, deltaTime, true);
            record.ownVelocity = velocity;
            record.ownSpin = spin;
            record.driven = true;
            record.pose = {b2ToVec2(now.p), now.q};
            return true;
        }

        PhysicsBodyRefusal Sync(PhysicsWorld2DState& state, PhysicsBodyRecord& record, float deltaTime) {
            const SceneNode& node = record.component->GetNode();
            const TransformComponent* const transform = node.FindTransform();
            if (transform == nullptr) {
                return PhysicsBodyRefusal::NoTransform;
            }
            if (record.underMovingBody && record.component->GetBodyType() == RigidBodyType::Dynamic) {
                return PhysicsBodyRefusal::MovingBodyAbove;
            }
            const Optional<PhysicsFrame> above = ComposeAbove(node);
            if (!above) {
                return PhysicsBodyRefusal::UnevenScaleAbove;
            }
            const PhysicsBodyInputs inputs = ReadBodyInputs(node, *transform, *above);
            const bool made = b2Body_IsValid(record.body);
            if (made && inputs == record.seen) {
                return PhysicsBodyRefusal::None;
            }
            const Optional<b2Transform> pose = ToBodyPose(inputs, state.unitsPerMeter);
            if (!pose) {
                return PhysicsBodyRefusal::OutOfReach;
            }
            if (!made) {
                CreateBody(state, record, inputs, *pose);
                return PhysicsBodyRefusal::None;
            }
            const bool carried = inputs.IsOwnSame(record.seen) && b2Body_GetType(record.body) == b2_kinematicBody;
            if (!carried || !Drive(state, record, *pose, deltaTime)) {
                Teleport(record, *pose);
            }
            record.seen = inputs;
            return PhysicsBodyRefusal::None;
        }

    }  // namespace

    void DestroyPhysicsBody(PhysicsWorld2DState& state, b2BodyId body) {
        if (b2Body_IsValid(body)) {
            KeepPhysicsBodyShapes(state, body);
            b2DestroyBody(body);
        }
    }

    void SyncPhysicsBodies(PhysicsWorld2DState& state, float deltaTime) {
        for (PhysicsBodyRecord& record : state.bodies.GetAll()) {
            const PhysicsBodyRefusal refusal = Sync(state, record, deltaTime);
            if (refusal != PhysicsBodyRefusal::None) {
                DestroyPhysicsBody(state, record.body);
                record.body = b2_nullBodyId;
                if (refusal != record.refused) {
                    const SceneNode& node = record.component->GetNode();
                    LOG_ERROR("Physics: no body for the node '{}': {}", PhysicsNodePath(node), DescribeBodyRefusal(refusal, node));
                }
            }
            record.refused = refusal;
        }
    }

    void PushPhysicsBodies(PhysicsWorld2DState& state, float deltaTime) {
        const double units = state.unitsPerMeter;
        for (PhysicsBodyRecord& record : state.bodies.GetAll()) {
            const Optional<RigidBodyPushes> pushes = record.component->TakePushes();
            if (!pushes || !b2Body_IsValid(record.body) || !b2Body_IsEnabled(record.body) || b2Body_GetType(record.body) != b2_dynamicBody) {
                continue;
            }
            // Box2D gives a body without mass no inverse of it, so nothing pushes it
            const float mass = b2Body_GetMass(record.body);
            const float inertia = b2Body_GetRotationalInertia(record.body);
            const double perImpulse = mass > 0.0f ? 1.0 / mass : 0.0;
            const double perAngularImpulse = inertia > 0.0f ? 1.0 / inertia : 0.0;
            const PhysicsPush force = CheckPush({pushes->force.x, pushes->force.y, 0.0f}, units, perImpulse * deltaTime, PhysicsLimits::kMaxSpeed);
            const PhysicsPush impulse = CheckPush({pushes->impulse.x, pushes->impulse.y, 0.0f}, units, perImpulse, PhysicsLimits::kMaxSpeed);
            const PhysicsPush torque = CheckPush({0.0f, 0.0f, pushes->torque.z}, units * units, perAngularImpulse * deltaTime, PhysicsLimits::kMaxAngularSpeed);
            if (force.value != Vec3{}) {
                b2Body_ApplyForceToCenter(record.body, {force.value.x, force.value.y}, true);
            }
            if (impulse.value != Vec3{}) {
                b2Body_ApplyLinearImpulseToCenter(record.body, {impulse.value.x, impulse.value.y}, true);
            }
            if (torque.value.z != 0.0f) {
                b2Body_ApplyTorque(record.body, torque.value.z, true);
            }
            if ((force.cut || impulse.cut || torque.cut) && !record.reported) {
                ComponentProblems problems;
                ReportPushCut(problems);
                Report(record, problems);
            }
        }
    }

    void SettlePhysicsBodies(PhysicsWorld2DState& state) {
        for (PhysicsBodyRecord& record : state.bodies.GetAll()) {
            if (record.driven) {
                b2Body_SetLinearVelocity(record.body, record.ownVelocity);
                b2Body_SetAngularVelocity(record.body, record.ownSpin);
                record.driven = false;
            }
            if (record.wake) {
                if (b2Body_IsValid(record.body)) {
                    b2Body_WakeTouching(record.body);
                }
                record.wake = false;
            }
        }
    }

    void WritePhysicsBodies(PhysicsWorld2DState& state) {
        const b2BodyEvents events = b2World_GetBodyEvents(state.world);
        for (int32_t i = 0; i < events.moveCount; ++i) {
            const b2BodyMoveEvent& event = events.moveEvents[i];
            const RigidBodyComponent& component = *static_cast<const RigidBodyComponent*>(event.userData);
            PhysicsBodyRecord& record = state.bodies.Get(component);
            const b2Transform pose{b2ToVec2(event.transform.p), event.transform.q};
            bool turned = pose.q.c != record.pose.q.c || pose.q.s != record.pose.q.s;
            // What a kinematic body has no velocity for, it went only where its node carried it, and the node is what says that exactly
            if (b2Body_GetType(event.bodyId) == b2_kinematicBody) {
                const b2Vec2 velocity = b2Body_GetLinearVelocity(event.bodyId);
                turned = turned && b2Body_GetAngularVelocity(event.bodyId) != 0.0f;
                if (velocity.x == 0.0f && velocity.y == 0.0f && !turned) {
                    continue;
                }
            }
            TransformComponent* const transform = component.GetNode().FindTransform();
            if (transform == nullptr || (!turned && pose.p.x == record.pose.p.x && pose.p.y == record.pose.p.y)) {
                continue;
            }
            WritePivot(record.seen, {pose.p.x * state.unitsPerMeter, pose.p.y * state.unitsPerMeter}, *transform);
            // A body that did not turn keeps the rotation of its transform as it is, a tilt off the Z axis included
            if (turned) {
                WriteHeading(record.seen.above, pose.q, *transform);
                record.seen.rotation = transform->GetRotation();
            }
            const Vec2 position = transform->GetPosition2D();
            record.seen.position = {position.x, position.y};
            record.pose = pose;
        }
    }

    void ApplyPhysicsBodyVelocities(PhysicsWorld2DState& state, PhysicsBodyRecord& record) {
        const RigidBodySettings settings = record.component->GetSettings();
        ComponentProblems problems;
        b2Body_SetLinearVelocity(record.body, CheckLinearVelocity(settings.linearVelocity, state.unitsPerMeter, problems));
        b2Body_SetAngularVelocity(record.body, CheckAngularVelocity(settings.angularVelocity, problems));
        record.applied.linearVelocity = settings.linearVelocity;
        record.applied.angularVelocity = settings.angularVelocity;
        LogPhysicsProblems(*record.component, problems);
    }

    void ApplyHeldPhysicsBodyVelocities(PhysicsWorld2DState& state, PhysicsBodyRecord& record) {
        RigidBodyComponent& component = *record.component;
        ComponentProblems problems;
        if (const Optional<Vec3> linear = component.GetHeldLinearVelocity()) {
            b2Body_SetLinearVelocity(record.body, CheckLinearVelocity(*linear, state.unitsPerMeter, problems));
        }
        if (const Optional<Vec3> angular = component.GetHeldAngularVelocity()) {
            b2Body_SetAngularVelocity(record.body, CheckAngularVelocity(*angular, problems));
        }
        component.DropHeldVelocities();
        LogPhysicsProblems(component, problems);
    }

    void ApplyPhysicsBodyField(PhysicsWorld2DState& state, PhysicsBodyRecord& record, StringView field) {
        record.reported = false;
        const RigidBodySettings settings = record.component->GetSettings();
        // The type of a body says what may stand below it, and a body that is refused for its type may now be made
        if (field.empty() ? settings.bodyType != record.applied.bodyType : field == "bodyType") {
            state.structureStale = true;
        }
        if (!b2Body_IsValid(record.body)) {
            return;  // made from the fields
        }
        ComponentProblems problems;
        const auto apply = [&field, &settings, &record](StringView name, auto member, auto&& give) {
            if (field.empty() ? !(settings.*member == record.applied.*member) : field == name) {
                record.applied.*member = settings.*member;
                give(settings.*member);
            }
        };
        apply("bodyType", &RigidBodySettings::bodyType, [&state, &record](RigidBodyType type) {
            const bool wasStatic = b2Body_GetType(record.body) == b2_staticBody;
            b2Body_SetType(record.body, ToBox2d(type));
            // Box2D keeps no velocity for a static body: one that starts to move starts with the fields
            if (wasStatic && type != RigidBodyType::Static) {
                ApplyPhysicsBodyVelocities(state, record);
            }
        });
        apply("linearVelocity", &RigidBodySettings::linearVelocity,
              [&state, &record, &problems](const Vec3& velocity) { b2Body_SetLinearVelocity(record.body, CheckLinearVelocity(velocity, state.unitsPerMeter, problems)); });
        apply("angularVelocity", &RigidBodySettings::angularVelocity, [&record, &problems](const Vec3& velocity) { b2Body_SetAngularVelocity(record.body, CheckAngularVelocity(velocity, problems)); });
        apply("linearDamping", &RigidBodySettings::linearDamping, [&record, &problems](float damping) { b2Body_SetLinearDamping(record.body, CheckLinearDamping(damping, problems)); });
        apply("angularDamping", &RigidBodySettings::angularDamping, [&record, &problems](float damping) { b2Body_SetAngularDamping(record.body, CheckAngularDamping(damping, problems)); });
        apply("gravityScale", &RigidBodySettings::gravityScale, [&record, &problems](float scale) {
            b2Body_SetGravityScale(record.body, CheckGravityScale(scale, problems));
            b2Body_SetAwake(record.body, true);
        });
        apply("fixedRotation", &RigidBodySettings::fixedRotation, [&record](bool fixed) {
            b2MotionLocks locks = b2Body_GetMotionLocks(record.body);
            locks.angularZ = fixed;
            b2Body_SetMotionLocks(record.body, locks);
        });
        apply("bullet", &RigidBodySettings::bullet, [&record](bool bullet) { b2Body_SetBullet(record.body, bullet); });
        apply("sleepAllowed", &RigidBodySettings::sleepAllowed, [&record](bool allowed) { b2Body_EnableSleeping(record.body, allowed); });
        LogPhysicsProblems(*record.component, problems);
    }

}  // namespace BECore
