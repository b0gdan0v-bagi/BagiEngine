#include "PhysicsCharacters3D.h"

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Geometry/Plane.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <Jolt/Physics/Collision/ShapeFilter.h>
#include <Jolt/Physics/PhysicsSystem.h>
// clang-format on
#include <BECore/Scene/Components/TransformComponent.h>
#include <EASTL/sort.h>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Components/MeshColliderComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/TerrainColliderComponent.h>
#include <Physics/Jolt/ColliderTag3D.h>
#include <Physics/Jolt/JoltLayers.h>
#include <Physics/Jolt/PhysicsContacts3D.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>
#include <cfloat>

namespace BECore {

    namespace {

        // How much faster than its ground a character may go up and still be taken as standing on it (CharacterVirtual.h, "ExtendedUpdate")
        constexpr float kLeavingSpeed = 0.1f;

        /// Meets the shapes whose collider the character's layer and mask let it see, each in the other's mask as between bodies
        class CharacterShapeFilter final : public JPH::ShapeFilter {
        public:
            explicit CharacterShapeFilter(const ColliderTag3D& self) : _self(self) {}

            using JPH::ShapeFilter::ShouldCollide;

            bool ShouldCollide(const JPH::Shape* /*shape1*/, const JPH::SubShapeID& /*sub1*/, const JPH::Shape* shape2, const JPH::SubShapeID& /*sub2*/) const override {
                // Only the shape of a collider carries a tag, not what wraps or joins it
                const ColliderTag3D* const tag = reinterpret_cast<const ColliderTag3D*>(static_cast<uintptr_t>(shape2->GetUserData()));
                return tag == nullptr || Meets(_self, *tag);
            }

        private:
            const ColliderTag3D& _self;
        };

        /// The part of the shape that can stand on something: from its lowest point up to the middle of a capsule's lower round end
        JPH::Plane SupportingVolumeOf(const JPH::Shape& shape) {
            const JPH::AABox bounds = shape.GetLocalBounds();  // about the centre of mass
            const JPH::Vec3 half = bounds.GetExtent();
            const float limit = shape.GetCenterOfMass().GetY() + bounds.mMin.GetY() + eastl::min(half.GetX(), half.GetZ());
            return JPH::Plane(JPH::Vec3::sAxisY(), -limit);
        }

        void ApplyValues(PhysicsCharacterRecord3D& record, float unitsPerMeter) {
            ComponentProblems problems;
            record.values = CheckCharacterValues3D(record.component->GetSettings(), unitsPerMeter, problems);
            LogPhysicsProblems(*record.component, problems);
            record.stale = false;
            record.character->SetMaxSlopeAngle(JPH::DegreesToRadians(record.values.maxSlope));
            record.character->SetMass(record.values.mass);
            record.character->SetMaxStrength(record.values.maxPushForce);
        }

        /// What the queries of one character's step take
        struct CharacterQueries {
            const JPH::BroadPhaseLayerFilter broadPhase;
            const JPH::ObjectLayerFilter objects;
            const JPH::BodyFilter bodies;
            const CharacterShapeFilter shapes;
            JPH::TempAllocator& allocator;
        };

        void Create(PhysicsWorld3DState& state, PhysicsCharacterRecord3D& record, const BodyPose3D& pose, const JPH::ShapeRefC& shape) {
            JPH::CharacterVirtualSettings settings;
            // The world's own order: Jolt's counter is of the process, and the id orders the contacts
            settings.mID = JPH::CharacterID(state.nextCharacterId++);
            settings.mShape = shape;
            settings.mSupportingVolume = SupportingVolumeOf(*shape);
            // The body the rest of the world meets: a character is none of Jolt's
            settings.mInnerBodyShape = shape;
            settings.mInnerBodyLayer = JoltObjectLayers::kMoving;
            SceneNode& node = record.component->GetNode();
            record.character = new JPH::CharacterVirtual(&settings, JPH::RVec3(pose.position), pose.rotation, ToBodyUserData3D(node), &state.world.GetSystem());
            const bool noRoom = record.character->GetInnerBodyID().IsInvalid();
            if (noRoom && !record.noRoom) {
                LOG_ERROR("Physics: no body for the character of the node '{}', so nothing else meets it: Jolt has no room for another one, raise 'maxBodies' of the PhysicsWorld3DComponent",
                          PhysicsNodePath(node));
            }
            record.noRoom = noRoom;
            record.shape = shape;
            record.seen = record.inputs;
            record.stale = true;
            GiveHeldCharacterMotion3D(state, record);
        }

        /// Takes what was written to the node and the shape since the last step
        void TakeChanges(PhysicsWorld3DState& state, PhysicsCharacterRecord3D& record, const BodyPose3D& pose, const JPH::ShapeRefC& shape, const CharacterQueries& queries) {
            JPH::CharacterVirtual& character = *record.character;
            const JPH::BodyID body = character.GetInnerBodyID();
            if (shape != record.shape) {
                if (!body.IsInvalid()) {
                    WakePhysicsPartners(state, body);
                    KeepPhysicsPairsOf(state, body);
                    character.SetInnerBodyShape(shape);
                }
                character.SetShape(shape, FLT_MAX, queries.broadPhase, queries.objects, queries.bodies, queries.shapes, queries.allocator);
                character.SetSupportingVolume(SupportingVolumeOf(*shape));
                record.shape = shape;
            }
            if (record.inputs == record.seen) {
                return;
            }
            if (!body.IsInvalid()) {
                WakePhysicsPartners(state, body);
            }
            character.SetRotation(pose.rotation);
            // A teleport; the velocity stays
            if (!(record.inputs.position == record.seen.position && record.inputs.above == record.seen.above)) {
                character.SetPosition(JPH::RVec3(pose.position));
                character.RefreshContacts(queries.broadPhase, queries.objects, queries.bodies, queries.shapes, queries.allocator);
            }
            record.seen = record.inputs;
        }

        /// The velocity of the step, as CharacterVirtual.h describes above ExtendedUpdate(); @p move is what it walks with, in metres a second
        JPH::Vec3 VelocityOf(const PhysicsCharacterRecord3D& record, const JPH::Vec3& move, const JPH::Vec3& gravity, float unitsPerMeter, float deltaTime) {
            JPH::CharacterVirtual& character = *record.character;
            const JPH::Vec3 up = character.GetUp();
            // The platform may have been driven since the contacts were taken
            character.UpdateGroundVelocity();
            const JPH::Vec3 vertical = up * character.GetLinearVelocity().Dot(up);
            const JPH::Vec3 ground = character.GetGroundVelocity();
            const bool stands = character.GetGroundState() == JPH::CharacterBase::EGroundState::OnGround && (vertical - ground).Dot(up) < kLeavingSpeed;
            JPH::Vec3 velocity = vertical;
            if (stands) {
                velocity = ground;
                velocity += up * eastl::min(record.jumpSpeed / unitsPerMeter, PhysicsLimits::kMaxSpeed);
            }
            velocity += gravity * deltaTime;
            velocity += move - up * move.Dot(up);
            return velocity;
        }

        /// Keeps the vertical speed from growing against what stops the character without holding it: a ceiling, or slopes it is wedged between
        void DropBlockedSpeed(JPH::CharacterVirtual& character, const JPH::Vec3& moved) {
            const JPH::Vec3 up = character.GetUp();
            const float vertical = character.GetLinearVelocity().Dot(up);
            const float reached = moved.Dot(up);
            if ((vertical > 0.0f && reached <= 0.0f) || (vertical < 0.0f && reached >= 0.0f)) {
                character.SetLinearVelocity(character.GetLinearVelocity() - up * vertical);
            }
        }

        void ReadGround(const PhysicsWorld3DState& state, PhysicsCharacterRecord3D& record) {
            const JPH::CharacterVirtual& character = *record.character;
            SceneNode* ground = nullptr;
            if (character.GetGroundState() != JPH::CharacterBase::EGroundState::InAir) {
                const JPH::Body* const body = state.world.GetSystem().GetBodyLockInterfaceNoLock().TryGetBody(character.GetGroundBodyID());
                const ColliderTag3D* const tag = body != nullptr ? FindColliderTag3D(*body, character.GetGroundSubShapeID()) : nullptr;
                if (tag != nullptr && tag->collider != nullptr) {
                    ground = &tag->collider->GetNode();
                }
            }
            if (record.ground.Get() != ground) {
                record.ground = IntrusivePtr<SceneNode>(ground);
            }
        }

        void Move(PhysicsWorld3DState& state, PhysicsCharacterRecord3D& record, float deltaTime, const CharacterQueries& queries) {
            JPH::CharacterVirtual& character = *record.character;
            const float unitsPerMeter = state.built.unitsPerMeter;
            const JPH::Vec3 gravity = ToJolt(state.built.gravity) * record.values.gravityScale;
            const JPH::Vec3 move = record.walk.state == CharacterWalkState::Walking ? FindPhysicsWalkVelocity3D(state, record, deltaTime) : ToJolt(record.values.moveVelocity);
            character.SetLinearVelocity(VelocityOf(record, move, gravity, unitsPerMeter, deltaTime));
            JPH::CharacterVirtual::ExtendedUpdateSettings settings;
            const float step = record.values.stepHeight;
            settings.mStickToFloorStepDown = -character.GetUp() * step;
            settings.mWalkStairsStepUp = character.GetUp() * step;
            const JPH::Vec3 before = JPH::Vec3(character.GetPosition());
            character.ExtendedUpdate(deltaTime, gravity, settings, queries.broadPhase, queries.objects, queries.bodies, queries.shapes, queries.allocator);
            const JPH::Vec3 position = JPH::Vec3(character.GetPosition());
            const JPH::Vec3 moved = position - before;
            DropBlockedSpeed(character, moved);
            record.velocity = ToVec3(moved * (unitsPerMeter / deltaTime));
            ReadGround(state, record);
            TransformComponent* const transform = record.component->GetNode().FindTransform();
            if (position == before) {
                return;
            }
            if (!character.GetInnerBodyID().IsInvalid()) {
                state.movedCharacterBodies.push_back(character.GetInnerBodyID().GetIndexAndSequenceNumber());
            }
            if (transform != nullptr) {
                WritePosition3D(record.seen.above, position * unitsPerMeter, *transform);
                record.seen.position = transform->GetPosition();
            }
        }

    }  // namespace

    PhysicsCharacterCheck3D CheckCharacter3D(const CharacterControllerComponent& controller, const SceneNode& node, float unitsPerMeter) {
        PhysicsCharacterCheck3D check;
        const auto refuse = [&check](PhysicsCharacterRefusal refusal) {
            check.refusal = refusal;
            return check;
        };
        if (FindCharacterComponent(node) != &controller) {
            return refuse(PhysicsCharacterRefusal::SecondController);
        }
        if (FindBodyComponent(node) != nullptr) {
            return refuse(PhysicsCharacterRefusal::BodyOnNode);
        }
        const TransformComponent* const transform = node.FindTransform();
        if (transform == nullptr) {
            return refuse(PhysicsCharacterRefusal::NoTransform);
        }
        if (FindMovingBodyNodeAbove(node) != nullptr) {
            return refuse(PhysicsCharacterRefusal::MovingBodyAbove);
        }
        const Optional<PhysicsFrame3D> above = ComposeAbove3D(node);
        if (!above || !FindEvenScale3D(node)) {
            return refuse(PhysicsCharacterRefusal::UnevenScale);
        }
        check.inputs = ReadBodyInputs3D(*transform, *above);
        if (!ToBodyPose3D(check.inputs, unitsPerMeter)) {
            return refuse(PhysicsCharacterRefusal::OutOfReach);
        }
        check.collider = FindCharacterCollider(node);
        if (check.collider == nullptr) {
            return refuse(HasSolidCollider(node) ? PhysicsCharacterRefusal::ColliderDisabled : PhysicsCharacterRefusal::NoCollider);
        }
        if (dynamic_cast<const MeshColliderComponent*>(check.collider) != nullptr || dynamic_cast<const TerrainColliderComponent*>(check.collider) != nullptr) {
            return refuse(PhysicsCharacterRefusal::MeshCollider);
        }
        return check;
    }

    String DescribeCharacterRefusal3D(PhysicsCharacterRefusal refusal, const SceneNode& node) {
        switch (refusal) {
            case PhysicsCharacterRefusal::None:
            case PhysicsCharacterRefusal::ColliderDisabled:
                break;
            case PhysicsCharacterRefusal::TwoDimensional:
                return "the scene is simulated in 2D, which has no character";
            case PhysicsCharacterRefusal::BodyOnNode:
                return "the node holds a RigidBodyComponent too, and a CharacterControllerComponent takes the place of one";
            case PhysicsCharacterRefusal::NoTransform:
                return "the node has no TransformComponent";
            case PhysicsCharacterRefusal::MovingBodyAbove: {
                const SceneNode* const above = FindMovingBodyNodeAbove(node);
                return Format("the node '{}' above has a body that is not static, and the two would fight over the pose", above != nullptr ? PhysicsNodePath(*above) : String());
            }
            case PhysicsCharacterRefusal::UnevenScale:
                return "a scale of the node or above it is not even and positive";
            case PhysicsCharacterRefusal::OutOfReach:
                return Format("the node is farther than {} m from the origin, or its place is not a number", PhysicsLimits::kMaxMetres);
            case PhysicsCharacterRefusal::NoCollider:
                return "the node has no collider that is no sensor to take its shape from";
            case PhysicsCharacterRefusal::MeshCollider:
                return "a mesh cannot be the shape of a character, nor can a terrain: use a sphere, box, capsule or convex hull";
            case PhysicsCharacterRefusal::SecondController:
                return "the node holds another CharacterControllerComponent ahead of this one, and a node is one character";
        }
        return {};
    }

    void SyncPhysicsCharacters3D(PhysicsWorld3DState& state) {
        for (PhysicsCharacterRecord3D& record : state.characters.GetAll()) {
            record.collider = nullptr;
            if (!record.component->IsEnabled()) {
                DropPhysicsCharacter3D(state, record);
                continue;
            }
            const SceneNode& node = record.component->GetNode();
            const PhysicsCharacterCheck3D check = CheckCharacter3D(*record.component, node, state.built.unitsPerMeter);
            if (check.refusal != PhysicsCharacterRefusal::None) {
                DropPhysicsCharacter3D(state, record);
                if (check.refusal != record.refused && check.refusal != PhysicsCharacterRefusal::ColliderDisabled) {
                    LOG_ERROR("Physics: no character for the node '{}': {}", PhysicsNodePath(node), DescribeCharacterRefusal3D(check.refusal, node));
                }
            } else {
                record.collider = check.collider;
                record.inputs = check.inputs;
            }
            record.refused = check.refusal;
        }
    }

    void StepPhysicsCharacters3D(PhysicsWorld3DState& state, float deltaTime) {
        for (PhysicsCharacterRecord3D& record : state.characters.GetAll()) {
            if (record.collider == nullptr) {
                continue;
            }
            const PhysicsColliderRecord3D& shaped = state.colliders.Get(*record.collider);
            if (shaped.shape == nullptr) {  // the collider said why
                DropPhysicsCharacter3D(state, record);
                continue;
            }
            const CharacterQueries queries{{}, {}, {}, CharacterShapeFilter(*shaped.tag), state.world.GetTempAllocator()};
            BodyPose3D pose = ComposePose3D(record.inputs);
            pose.position /= state.built.unitsPerMeter;
            const bool fresh = record.character == nullptr;
            if (fresh) {
                Create(state, record, pose, shaped.shape);
            } else {
                TakeChanges(state, record, pose, shaped.shape, queries);
            }
            if (record.stale) {
                ApplyValues(record, state.built.unitsPerMeter);
            }
            if (fresh) {
                // So that one that stands on the floor where it was put starts on the ground
                record.character->RefreshContacts(queries.broadPhase, queries.objects, queries.bodies, queries.shapes, queries.allocator);
            }
            if (deltaTime > 0.0f) {
                Move(state, record, deltaTime, queries);
                AdvancePhysicsWalk3D(state, record, deltaTime);
            }
            record.jumpSpeed = 0.0f;
        }
        // Once for all of them: a pass over the pairs for each would cost characters times pairs
        eastl::sort(state.movedCharacterBodies.begin(), state.movedCharacterBodies.end());
        WakePhysicsPartners(state, state.movedCharacterBodies);
        state.movedCharacterBodies.clear();
    }

    void GiveHeldCharacterMotion3D(const PhysicsWorld3DState& state, PhysicsCharacterRecord3D& record) {
        const Optional<CharacterMotion>& held = record.component->GetHeldMotion();
        if (!held) {
            return;
        }
        ComponentProblems problems;
        record.character->SetLinearVelocity(ToJolt(CheckLinearVelocity3D(held->velocity, state.built.unitsPerMeter, problems)));
        // As Jump() takes it, which refuses what is not above 0
        record.jumpSpeed = held->jumpSpeed > 0.0f ? held->jumpSpeed : 0.0f;
        record.component->DropHeldMotion();
        LogPhysicsProblems(*record.component, problems);
    }

    void DropPhysicsCharacter3D(PhysicsWorld3DState& state, PhysicsCharacterRecord3D& record) {
        if (record.character != nullptr && !record.character->GetInnerBodyID().IsInvalid()) {
            WakePhysicsPartners(state, record.character->GetInnerBodyID());
            KeepPhysicsPairsOf(state, record.character->GetInnerBodyID());
        }
        record.character = nullptr;
        record.shape = nullptr;
        record.ground = nullptr;
        record.velocity = {};
        record.jumpSpeed = 0.0f;
        StopPhysicsWalk3D(record.walk);
    }

}  // namespace BECore
