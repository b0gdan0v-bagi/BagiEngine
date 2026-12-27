#include "PhysicsBodySync3D.h"

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/Shape/EmptyShape.h>
// clang-format on
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Jolt/PhysicsContacts3D.h>
#include <Physics/Jolt/PhysicsJointSync3D.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>
#include <cmath>

namespace BECore {

    namespace {

        // Each axis of a velocity is held to its limit, so its length may be up to the root of three times it; Jolt asserts on a velocity above its cap
        constexpr float kLengthOverAxis = 2.0f;

        JPH::EMotionType ToMotionType(RigidBodyType type) {
            switch (type) {
                case RigidBodyType::Static:
                    return JPH::EMotionType::Static;
                case RigidBodyType::Kinematic:
                    return JPH::EMotionType::Kinematic;
                case RigidBodyType::Dynamic:
                    break;
            }
            return JPH::EMotionType::Dynamic;
        }

        JPH::ObjectLayer ToLayer(RigidBodyType type) {
            return type == RigidBodyType::Static ? JoltObjectLayers::kNonMoving : JoltObjectLayers::kMoving;
        }

        JPH::EActivation ToActivation(RigidBodyType type) {
            return type == RigidBodyType::Static ? JPH::EActivation::DontActivate : JPH::EActivation::Activate;
        }

        JPH::EAllowedDOFs ToDegreesOfFreedom(bool fixedRotation) {
            return fixedRotation ? JPH::EAllowedDOFs::TranslationX | JPH::EAllowedDOFs::TranslationY | JPH::EAllowedDOFs::TranslationZ : JPH::EAllowedDOFs::All;
        }

        JPH::BodyInterface& Bodies(PhysicsWorld3DState& state) {
            return state.world.GetSystem().GetBodyInterfaceNoLock();
        }

        JPH::Body* FindJoltBody(PhysicsWorld3DState& state, const PhysicsBodyRecord3D& record) {
            return state.world.GetSystem().GetBodyLockInterfaceNoLock().TryGetBody(record.body);
        }

        /// A body whose shapes have no mass is given 1 kg and no gravity: Jolt takes no body without a mass, and Box2D leaves such a body weightless
        JPH::MassProperties MassOf(const JPH::Shape& shape, bool& massless) {
            JPH::MassProperties mass = shape.GetMassProperties();
            // An EmptyShape claims a mass of 1 kg for itself, which a body that has only sensors must not have
            massless = shape.GetSubType() == JPH::EShapeSubType::Empty || !(mass.mMass > 0.0f);
            if (massless) {
                mass.SetMassAndInertiaOfSolidBox(JPH::Vec3::sReplicate(1.0f), 1.0f);
            }
            // What the decomposition of the inertia expects of a matrix that is no transform
            mass.mInertia(3, 3) = 1.0f;
            return mass;
        }

        float GravityFactorOf(const PhysicsBodyRecord3D& record, float gravityScale) {
            return record.massless ? 0.0f : gravityScale;
        }

        void Report(PhysicsBodyRecord3D& record, const ComponentProblems& problems) {
            if (!record.reported && !problems.GetAll().empty()) {
                record.reported = true;
                LogPhysicsProblems(*record.component, problems);
            }
        }

        /// Wakes what rests on or touches the box of the body: after the body was moved or reshaped, which Jolt does not tell them
        void WakeAround(PhysicsWorld3DState& state, const PhysicsBodyRecord3D& record) {
            const JPH::Body* const body = FindJoltBody(state, record);
            if (body != nullptr && body->IsInBroadPhase()) {
                Bodies(state).ActivateBodiesInAABox(body->GetWorldSpaceBounds(), JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter());
            }
        }

        void CreateBody(PhysicsWorld3DState& state, PhysicsBodyRecord3D& record, const JPH::Shape& shape) {
            const RigidBodyComponent& component = *record.component;
            record.applied = component.GetSettings();
            ComponentProblems problems;
            // `applied` stays the fields: a velocity left by a load is what the body has reached, and no write of a field
            const PhysicsBodyValues3D values = CheckBodyValues3D(component.GetStartSettings(), state.built.unitsPerMeter, problems);
            Report(record, problems);

            const RigidBodyType type = record.applied.bodyType;
            JPH::BodyCreationSettings settings(&shape, record.pose.position, record.pose.rotation, ToMotionType(type), ToLayer(type));
            // A write of the type must not need a body made anew, which would lose the velocities
            settings.mAllowDynamicOrKinematic = true;
            settings.mUserData = ToBodyUserData3D(record.component->GetNode());
            settings.mOverrideMassProperties = JPH::EOverrideMassProperties::MassAndInertiaProvided;
            settings.mMassPropertiesOverride = MassOf(shape, record.massless);
            settings.mAllowedDOFs = ToDegreesOfFreedom(record.applied.fixedRotation);
            settings.mMotionQuality = record.applied.bullet ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete;
            settings.mAllowSleeping = record.applied.sleepAllowed;
            settings.mFriction = record.material.friction;
            settings.mRestitution = record.material.restitution;
            settings.mLinearDamping = values.linearDamping;
            settings.mAngularDamping = values.angularDamping;
            settings.mGravityFactor = GravityFactorOf(record, values.gravityScale);
            settings.mMaxLinearVelocity = kLengthOverAxis * PhysicsLimits::kMaxSpeed;
            settings.mMaxAngularVelocity = kLengthOverAxis * PhysicsLimits::kMaxAngularSpeed;
            if (type != RigidBodyType::Static) {
                settings.mLinearVelocity = ToJolt(values.linearVelocity);
                settings.mAngularVelocity = ToJolt(values.angularVelocity);
            }

            JPH::BodyInterface& bodies = Bodies(state);
            const JPH::Body* const body = bodies.CreateBody(settings);
            if (body == nullptr) {
                if (!record.noRoom) {
                    record.noRoom = true;
                    LOG_ERROR("Physics: no body for the node '{}': Jolt has no room for another one, raise 'maxBodies' of the PhysicsWorld3DComponent", PhysicsNodePath(component.GetNode()));
                }
                return;
            }
            record.noRoom = false;
            record.body = body->GetID();
            record.component->DropHeldVelocities();
            if (component.IsEnabled()) {
                bodies.AddBody(record.body, ToActivation(type));
            }
        }

        void Teleport(PhysicsWorld3DState& state, PhysicsBodyRecord3D& record, const BodyPose3D& pose) {
            // Jolt tells nothing of the pairs of a body that does not move by itself (asleep or static), so they end where it is taken from
            const JPH::Body* const body = FindJoltBody(state, record);
            if (body != nullptr && !body->IsActive()) {
                KeepPhysicsPairsOf(state, record.body);
            }
            // What rested on the body where it was
            WakeAround(state, record);
            Bodies(state).SetPositionAndRotation(record.body, pose.position, pose.rotation, ToActivation(record.applied.bodyType));
            record.pose = pose;
            record.wake = true;
        }

        /// Turns @p rotation by @p turn, an angle about an axis (its length the angle)
        JPH::Quat IntegrateRotation(const JPH::Quat& rotation, const JPH::Vec3& turn) {
            const float angle = turn.Length();
            if (!(angle > 0.0f)) {
                return rotation;
            }
            return (JPH::Quat::sRotation(turn / angle, angle) * rotation).Normalized();
        }

        /// Gives a kinematic body the velocity that takes it to @p target in the coming step, on top of its own; false where a step cannot go that far
        bool Drive(PhysicsWorld3DState& state, PhysicsBodyRecord3D& record, const BodyPose3D& target, float deltaTime) {
            JPH::BodyInterface& bodies = Bodies(state);
            const JPH::Body* const body = FindJoltBody(state, record);
            if (!(deltaTime > 0.0f) || body == nullptr || !body->IsInBroadPhase()) {
                return false;
            }
            const JPH::Vec3 velocity = body->GetLinearVelocity();
            const JPH::Vec3 spin = body->GetAngularVelocity();
            const JPH::Vec3 goalPosition = target.position + velocity * deltaTime;
            const JPH::Quat goalRotation = IntegrateRotation(target.rotation, spin * deltaTime);
            JPH::RVec3 position;
            JPH::Quat rotation;
            bodies.GetPositionAndRotation(record.body, position, rotation);
            // Jolt caps the speed and the turn of a body, which would leave it short of its node for good
            const JPH::Quat delta = goalRotation * rotation.Conjugated();
            const float turned = 2.0f * JPH::ATan2(delta.GetXYZ().Length(), std::abs(delta.GetW()));
            const JPH::MotionProperties* const motion = body->GetMotionProperties();
            if (!((goalPosition - position).Length() < motion->GetMaxLinearVelocity() * deltaTime && turned < motion->GetMaxAngularVelocity() * deltaTime)) {
                return false;
            }
            bodies.MoveKinematic(record.body, goalPosition, goalRotation, deltaTime);
            record.ownVelocity = velocity;
            record.ownSpin = spin;
            record.driven = true;
            record.pose = {position, rotation};
            return true;
        }

        PhysicsBodyRefusal Sync(PhysicsWorld3DState& state, PhysicsBodyRecord3D& record, float deltaTime) {
            const SceneNode& node = record.component->GetNode();
            const TransformComponent* const transform = node.FindTransform();
            if (transform == nullptr) {
                return PhysicsBodyRefusal::NoTransform;
            }
            if (record.underMovingBody && record.component->GetBodyType() == RigidBodyType::Dynamic) {
                return PhysicsBodyRefusal::MovingBodyAbove;
            }
            const Optional<PhysicsFrame3D> above = ComposeAbove3D(node);
            if (!above) {
                return PhysicsBodyRefusal::UnevenScaleAbove;
            }
            const PhysicsBodyInputs3D inputs = ReadBodyInputs3D(*transform, *above);
            const bool made = !record.body.IsInvalid();
            if (made && inputs == record.seen) {
                return PhysicsBodyRefusal::None;
            }
            const Optional<BodyPose3D> pose = ToBodyPose3D(inputs, state.built.unitsPerMeter);
            if (!pose) {
                return PhysicsBodyRefusal::OutOfReach;
            }
            if (!made) {
                // Made once it has a shape, from where it stands now
                record.seen = inputs;
                record.pose = *pose;
                return PhysicsBodyRefusal::None;
            }
            const bool carried = inputs.IsOwnSame(record.seen) && record.applied.bodyType == RigidBodyType::Kinematic;
            if (!carried || !Drive(state, record, *pose, deltaTime)) {
                Teleport(state, record, *pose);
            }
            record.seen = inputs;
            return PhysicsBodyRefusal::None;
        }

        /// Gives the body of @p record the mass of its shape and the degrees of freedom of its settings
        void ApplyMass(PhysicsWorld3DState& state, PhysicsBodyRecord3D& record) {
            JPH::Body* const body = FindJoltBody(state, record);
            // A static body made to be switched to a moving one has the properties too, though Jolt asserts when they are asked for in the usual way
            JPH::MotionProperties* const motion = body->GetMotionPropertiesUnchecked();
            if (motion != nullptr) {
                motion->SetMassProperties(ToDegreesOfFreedom(record.applied.fixedRotation), MassOf(*body->GetShape(), record.massless));
            }
            ComponentProblems ignored;  // the fields were checked when they were taken
            Bodies(state).SetGravityFactor(record.body, GravityFactorOf(record, CheckGravityScale(record.applied.gravityScale, ignored)));
        }

        void ReshapeBody(PhysicsWorld3DState& state, PhysicsBodyRecord3D& record, const JPH::Shape& shape) {
            JPH::BodyInterface& bodies = Bodies(state);
            // What Jolt says of the pairs of the old shape names sub shapes that may be other ones now
            KeepPhysicsPairsOf(state, record.body);
            // What rests on the body meets the new shape in this step
            WakeAround(state, record);
            bodies.SetShape(record.body, &shape, false, JPH::EActivation::DontActivate);
            ApplyMass(state, record);
            bodies.SetFriction(record.body, record.material.friction);
            bodies.SetRestitution(record.body, record.material.restitution);
            if (bodies.IsAdded(record.body) && record.applied.bodyType != RigidBodyType::Static) {
                bodies.ActivateBody(record.body);
            }
            record.wake = true;
        }

    }  // namespace

    void DestroyPhysicsBody3D(PhysicsWorld3DState& state, PhysicsBodyRecord3D& record) {
        if (record.body.IsInvalid()) {
            return;
        }
        JPH::BodyInterface& bodies = Bodies(state);
        KeepPhysicsPairsOf(state, record.body);
        DropPhysicsJointsOf3D(state, record.body);
        if (bodies.IsAdded(record.body)) {
            // What rested on it
            WakeAround(state, record);
            bodies.RemoveBody(record.body);
        }
        bodies.DestroyBody(record.body);
        record.body = JPH::BodyID();
        record.shapes.clear();
        record.driven = false;
        record.wake = false;
    }

    void SyncPhysicsBodies3D(PhysicsWorld3DState& state, float deltaTime) {
        for (PhysicsBodyRecord3D& record : state.bodies.GetAll()) {
            record.nextShapes.clear();
            record.nextSensors = 0;
            const PhysicsBodyRefusal refusal = Sync(state, record, deltaTime);
            if (refusal != PhysicsBodyRefusal::None) {
                DestroyPhysicsBody3D(state, record);
                if (refusal != record.refused) {
                    const SceneNode& node = record.component->GetNode();
                    LOG_ERROR("Physics: no body for the node '{}': {}", PhysicsNodePath(node), DescribeBodyRefusal(refusal, node));
                }
            }
            record.refused = refusal;
        }
    }

    void SyncPhysicsBodyShapes3D(PhysicsWorld3DState& state) {
        for (PhysicsBodyRecord3D& record : state.bodies.GetAll()) {
            if (record.refused != PhysicsBodyRefusal::None) {
                continue;
            }
            if (record.nextShapes.empty()) {
                if (record.nextSensors == 0 && !record.jointed) {
                    DestroyPhysicsBody3D(state, record);
                    continue;
                }
                // The body takes part for its sensors, which are not in it, or for a joint: it moves, and meets nothing
                if (state.emptyShape == nullptr) {
                    state.emptyShape = new JPH::EmptyShape();
                }
                record.nextShapes.push_back(state.emptyShape);
            }
            const bool made = !record.body.IsInvalid();
            if (made && record.nextShapes == record.shapes) {
                continue;
            }
            const JPH::ShapeRefC shape = CombineShapes3D({record.nextShapes.data(), record.nextShapes.size()});
            if (shape == nullptr) {
                continue;
            }
            if (made) {
                ReshapeBody(state, record, *shape);
            } else {
                CreateBody(state, record, *shape);
                if (record.body.IsInvalid()) {
                    continue;
                }
            }
            record.shapes.swap(record.nextShapes);
        }
    }

    void PushPhysicsBodies3D(PhysicsWorld3DState& state, float deltaTime) {
        const double units = state.built.unitsPerMeter;
        JPH::BodyInterface& bodies = Bodies(state);
        for (PhysicsBodyRecord3D& record : state.bodies.GetAll()) {
            const Optional<RigidBodyPushes> pushes = record.component->TakePushes();
            if (!pushes || record.body.IsInvalid() || !bodies.IsAdded(record.body)) {
                continue;
            }
            const JPH::Body* const body = FindJoltBody(state, record);
            if (!body->IsDynamic()) {
                continue;
            }
            const JPH::MotionProperties& motion = *body->GetMotionProperties();
            const double perImpulse = motion.GetInverseMass();
            // The easiest axis to turn about bounds what a torque does about any
            const double perAngularImpulse = motion.GetInverseInertiaDiagonal().ReduceMax();
            const PhysicsPush force = CheckPush(pushes->force, units, perImpulse * deltaTime, PhysicsLimits::kMaxSpeed);
            const PhysicsPush impulse = CheckPush(pushes->impulse, units, perImpulse, PhysicsLimits::kMaxSpeed);
            const PhysicsPush torque = CheckPush(pushes->torque, units * units, perAngularImpulse * deltaTime, PhysicsLimits::kMaxAngularSpeed);
            if (force.value != Vec3{}) {
                bodies.AddForce(record.body, ToJolt(force.value), JPH::EActivation::Activate);
            }
            if (impulse.value != Vec3{}) {
                bodies.AddImpulse(record.body, ToJolt(impulse.value));
            }
            if (torque.value != Vec3{}) {
                bodies.AddTorque(record.body, ToJolt(torque.value), JPH::EActivation::Activate);
            }
            if ((force.cut || impulse.cut || torque.cut) && !record.reported) {
                ComponentProblems problems;
                ReportPushCut(problems);
                Report(record, problems);
            }
        }
    }

    void SettlePhysicsBodies3D(PhysicsWorld3DState& state) {
        JPH::BodyInterface& bodies = Bodies(state);
        for (PhysicsBodyRecord3D& record : state.bodies.GetAll()) {
            if (record.driven) {
                bodies.SetLinearVelocity(record.body, record.ownVelocity);
                bodies.SetAngularVelocity(record.body, record.ownSpin);
                record.driven = false;
            }
            if (record.wake) {
                if (!record.body.IsInvalid()) {
                    WakeAround(state, record);
                }
                record.wake = false;
            }
        }
    }

    void WritePhysicsBodies3D(PhysicsWorld3DState& state) {
        JPH::BodyInterface& bodies = Bodies(state);
        const float unitsPerMeter = state.built.unitsPerMeter;
        for (PhysicsBodyRecord3D& record : state.bodies.GetAll()) {
            if (record.body.IsInvalid() || record.applied.bodyType == RigidBodyType::Static || !bodies.IsAdded(record.body)) {
                continue;
            }
            JPH::RVec3 position;
            JPH::Quat rotation;
            bodies.GetPositionAndRotation(record.body, position, rotation);
            const bool moved = position != record.pose.position;
            bool turned = rotation != record.pose.rotation;
            // What a kinematic body has no velocity for, it went only where its node carried it, and the node is what says that exactly
            if (record.applied.bodyType == RigidBodyType::Kinematic) {
                turned = turned && bodies.GetAngularVelocity(record.body) != JPH::Vec3::sZero();
                if (bodies.GetLinearVelocity(record.body) == JPH::Vec3::sZero() && !turned) {
                    continue;
                }
            }
            TransformComponent* const transform = record.component->GetNode().FindTransform();
            if (transform == nullptr || (!turned && !moved)) {
                continue;
            }
            // A body that did not turn keeps the rotation of its transform as it is, the bits it was authored with
            if (turned) {
                WritePose3D(record.seen.above, {position * unitsPerMeter, rotation}, *transform);
                record.seen.rotation = transform->GetRotation();
            } else {
                WritePosition3D(record.seen.above, position * unitsPerMeter, *transform);
            }
            record.seen.position = transform->GetPosition();
            record.pose = {position, rotation};
        }
    }

    void ApplyPhysicsBodyVelocities3D(PhysicsWorld3DState& state, PhysicsBodyRecord3D& record) {
        if (record.body.IsInvalid() || record.applied.bodyType == RigidBodyType::Static) {
            return;
        }
        const RigidBodySettings settings = record.component->GetSettings();
        ComponentProblems problems;
        JPH::BodyInterface& bodies = Bodies(state);
        bodies.SetLinearVelocity(record.body, ToJolt(CheckLinearVelocity3D(settings.linearVelocity, state.built.unitsPerMeter, problems)));
        bodies.SetAngularVelocity(record.body, ToJolt(CheckAngularVelocity3D(settings.angularVelocity, problems)));
        if (bodies.IsAdded(record.body)) {
            bodies.ActivateBody(record.body);
        }
        record.applied.linearVelocity = settings.linearVelocity;
        record.applied.angularVelocity = settings.angularVelocity;
        LogPhysicsProblems(*record.component, problems);
    }

    void ApplyHeldPhysicsBodyVelocities3D(PhysicsWorld3DState& state, PhysicsBodyRecord3D& record) {
        JPH::BodyInterface& bodies = Bodies(state);
        if (record.body.IsInvalid() || record.applied.bodyType == RigidBodyType::Static || !bodies.IsAdded(record.body)) {
            return;
        }
        RigidBodyComponent& component = *record.component;
        ComponentProblems problems;
        if (const Optional<Vec3> linear = component.GetHeldLinearVelocity()) {
            bodies.SetLinearVelocity(record.body, ToJolt(CheckLinearVelocity3D(*linear, state.built.unitsPerMeter, problems)));
        }
        if (const Optional<Vec3> angular = component.GetHeldAngularVelocity()) {
            bodies.SetAngularVelocity(record.body, ToJolt(CheckAngularVelocity3D(*angular, problems)));
        }
        bodies.ActivateBody(record.body);
        component.DropHeldVelocities();
        LogPhysicsProblems(component, problems);
    }

    void SwitchPhysicsBody3D(PhysicsWorld3DState& state, PhysicsBodyRecord3D& record, bool enabled) {
        if (record.body.IsInvalid()) {
            return;
        }
        JPH::BodyInterface& bodies = Bodies(state);
        if (!enabled) {
            KeepPhysicsPairsOf(state, record.body);
            DropPhysicsJointsOf3D(state, record.body);
            if (bodies.IsAdded(record.body)) {
                WakeAround(state, record);
                bodies.RemoveBody(record.body);
            }
            return;
        }
        if (!bodies.IsAdded(record.body)) {
            bodies.AddBody(record.body, ToActivation(record.applied.bodyType));
            // A body switched on starts with what the fields hold, which is also what was set while it was off
            ApplyPhysicsBodyVelocities3D(state, record);
        }
    }

    void ApplyPhysicsBodyField3D(PhysicsWorld3DState& state, PhysicsBodyRecord3D& record, StringView field) {
        record.reported = false;
        if (record.body.IsInvalid()) {
            return;  // made from the fields
        }
        const RigidBodySettings settings = record.component->GetSettings();
        ComponentProblems problems;
        JPH::BodyInterface& bodies = Bodies(state);
        const auto apply = [&field, &settings, &record](StringView name, auto member, auto&& give) {
            if (field.empty() ? !(settings.*member == record.applied.*member) : field == name) {
                record.applied.*member = settings.*member;
                give(settings.*member);
            }
        };
        const auto isStatic = [&record] { return record.applied.bodyType == RigidBodyType::Static; };
        const auto wake = [&bodies, &record] {
            if (bodies.IsAdded(record.body) && record.applied.bodyType != RigidBodyType::Static) {
                bodies.ActivateBody(record.body);
            }
        };
        apply("bodyType", &RigidBodySettings::bodyType, [&](RigidBodyType type) {
            const bool wasStatic = bodies.GetMotionType(record.body) == JPH::EMotionType::Static;
            bodies.SetMotionType(record.body, ToMotionType(type), ToActivation(type));
            bodies.SetObjectLayer(record.body, ToLayer(type));
            // Jolt keeps no velocity for a static body: one that starts to move starts with the fields
            if (wasStatic && type != RigidBodyType::Static) {
                ApplyPhysicsBodyVelocities3D(state, record);
            }
        });
        apply("linearVelocity", &RigidBodySettings::linearVelocity, [&](const Vec3& velocity) {
            if (!isStatic()) {
                bodies.SetLinearVelocity(record.body, ToJolt(CheckLinearVelocity3D(velocity, state.built.unitsPerMeter, problems)));
                wake();
            }
        });
        apply("angularVelocity", &RigidBodySettings::angularVelocity, [&](const Vec3& velocity) {
            if (!isStatic()) {
                bodies.SetAngularVelocity(record.body, ToJolt(CheckAngularVelocity3D(velocity, problems)));
                wake();
            }
        });
        // Unchecked: a static body has motion properties (it may turn dynamic), and Jolt asserts when they are asked for in the usual way
        const auto motion = [&state, &record] { return FindJoltBody(state, record)->GetMotionPropertiesUnchecked(); };
        apply("linearDamping", &RigidBodySettings::linearDamping, [&](float damping) {
            if (JPH::MotionProperties* const properties = motion()) {
                properties->SetLinearDamping(CheckLinearDamping(damping, problems));
            }
        });
        apply("angularDamping", &RigidBodySettings::angularDamping, [&](float damping) {
            if (JPH::MotionProperties* const properties = motion()) {
                properties->SetAngularDamping(CheckAngularDamping(damping, problems));
            }
        });
        apply("gravityScale", &RigidBodySettings::gravityScale, [&](float scale) {
            bodies.SetGravityFactor(record.body, GravityFactorOf(record, CheckGravityScale(scale, problems)));
            wake();
        });
        apply("fixedRotation", &RigidBodySettings::fixedRotation, [&](bool fixed) {
            ApplyMass(state, record);
            // Jolt keeps the spin a body had when its rotation was locked
            if (fixed && !isStatic()) {
                bodies.SetAngularVelocity(record.body, JPH::Vec3::sZero());
            }
        });
        apply("bullet", &RigidBodySettings::bullet, [&](bool bullet) { bodies.SetMotionQuality(record.body, bullet ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete); });
        apply("sleepAllowed", &RigidBodySettings::sleepAllowed, [&](bool allowed) {
            FindJoltBody(state, record)->SetAllowSleeping(allowed);
            if (!allowed) {
                wake();
            }
        });
        LogPhysicsProblems(*record.component, problems);
    }

}  // namespace BECore
