#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <Physics/Box2dTaskBridge.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Internal/ColliderShapeBuilder.h>
#include <Physics/Internal/PhysicsContactSend.h>
#include <Physics/Internal/PhysicsDebugGeometry.h>
#include <Physics/Internal/PhysicsJointBuilder.h>
#include <Physics/Internal/PhysicsLayers.h>
#include <Physics/Internal/PhysicsPose.h>
#include <Physics/Internal/PhysicsRecords.h>
#include <Physics/Internal/PhysicsRules.h>
#include <box2d/id.h>
#include <box2d/math_functions.h>
#include <cstdint>

namespace BECore {

    class ColliderComponent;
    class JointComponent;
    class PhysicsWorld2DComponent;

    struct PhysicsBodyRecord {
        RigidBodyComponent* component = nullptr;
        RigidBodyType type = RigidBodyType::Dynamic;  // as the structure was last read: a write of the type reads it again
        b2BodyId body = b2_nullBodyId;
        PhysicsBodyInputs seen;                   // of the node, as last taken from it or written into it
        b2Transform pose = b2Transform_identity;  // of the body in metres, as last given to it or read from it
        RigidBodySettings applied;                // the fields as the body last took them
        b2Vec2 ownVelocity{0.0f, 0.0f};           // with ownSpin: of a driven kinematic body, given back after the step
        float ownSpin = 0.0f;
        PhysicsBodyRefusal refused = PhysicsBodyRefusal::None;  // why there is no body, and that was logged
        bool underMovingBody = false;                           // as the tree was when its structure was last read
        bool driven = false;                                    // carried to a target in this step
        bool wake = false;                                      // moved or reshaped from outside: what touches it wakes after the step
        bool reported = false;                                  // a value out of range was logged
    };

    struct PhysicsColliderRecord {
        ColliderComponent* component = nullptr;
        RigidBodyComponent* owner = nullptr;  // as the tree was when its structure was last read
        b2ShapeId shape = b2_nullShapeId;     // stays behind, invalid, when Box2D destroys it with its body
        b2ChainId chain = b2_nullChainId;     // of a chain collider, which has no shape of its own
        b2BodyId builtOn = b2_nullBodyId;     // with built: what the last try to make the shape was for
        ColliderPlacement built;
        bool stale = true;      // to be made again whatever the placement says
        bool reported = false;  // what keeps it from being what was written was logged
    };

    struct PhysicsJointRecord {
        JointComponent* component = nullptr;
        PhysicsJointTargets targets;       // as the tree was when its structure was last read
        b2JointId joint = b2_nullJointId;  // stays behind, invalid, when Box2D destroys it with a body
        b2BodyId bodyA = b2_nullBodyId;    // with bodyB: the pair the zero and the length below are of
        b2BodyId bodyB = b2_nullBodyId;
        b2Rot reference = b2Rot_identity;                         // body A as body B saw it when the two were first joined
        float measuredLength = 0.0f;                              // between the anchors then, in metres
        PhysicsJointValues values;                                // of the fields as last checked
        PhysicsJointRefusal refused = PhysicsJointRefusal::None;  // why there is no joint, and that was logged
        bool stale = true;                                        // written since the fields were checked
    };

    /// Who a destroyed shape was, until the events of the next step that name it are read
    struct PhysicsLostShape {
        uint64_t id = 0;  // b2StoreShapeId()
        PhysicsContactSide side;
    };

    /// What a PhysicsWorld2D holds
    struct PhysicsWorld2DState {
        Vector<PhysicsWorld2DComponent*> worlds;  // in the order they registered; the first one runs the world
        PhysicsRecords<PhysicsBodyRecord> bodies;
        PhysicsRecords<PhysicsColliderRecord> colliders;
        PhysicsRecords<PhysicsJointRecord> joints;
        PhysicsLayers layers;
        PhysicsContactArrays contacts;        // of the last step, by kind
        Vector<PhysicsLostShape> lostShapes;  // of the shapes destroyed since
        Vector<b2ShapeId> shapeScratch;
        String pathSegment;                  // scratch of the paths of the joints
        Vector<b2Vec2> debugChain;           // of the debug draw without a world
        PhysicsDebugGeometry debugGeometry;  // of the last debug draw
        uint64_t stepCount = 0;
        UniquePtr<Box2dTaskBridge> bridge;  // of the world, which it outlives
        b2WorldId world = b2_nullWorldId;
        float unitsPerMeter = 0.0f;  // of the built world, as subSteps
        int32_t subSteps = 0;
        uint32_t threads = 0;        // PhysicsWorld2D::SetThreadCount()
        uint64_t seenMoveCount = 0;  // Scene::GetMoveCount() when the structure was last read
        bool structureStale = true;  // bodies or colliders came, left or changed their type, a joint came or was repathed: who owns what is read again
        bool buildFailed = false;
    };

}  // namespace BECore
