#pragma once

#include <BECore/Model/ModelResource.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Internal/PhysicsContactSend.h>
#include <Physics/Internal/PhysicsJointBuilder.h>
#include <Physics/Internal/PhysicsLayers.h>
#include <Physics/Internal/PhysicsRecords.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Internal/PhysicsWireframe3D.h>
#include <Physics/Jolt/Character/PhysicsCharacters3D.h>
#include <Physics/Jolt/ColliderShapeBuilder3D.h>
#include <Physics/Jolt/ColliderTag3D.h>
#include <Physics/Jolt/JoltJointFilter.h>
#include <Physics/Jolt/JoltWorld.h>
#include <Physics/Jolt/ModelShapeCache3D.h>
#include <Physics/Jolt/Navigation/NavSearch3D.h>
#include <Physics/Jolt/PhysicsContactListener3D.h>
#include <Physics/Jolt/PhysicsJointConstraints3D.h>
#include <Physics/Jolt/PhysicsPose3D.h>
#include <Physics/Jolt/PhysicsSensors3D.h>
#include <Physics/Jolt/Query/PhysicsQueryHits3D.h>
#include <Physics/Jolt/Rope/PhysicsRopes3D.h>
#include <Physics/Jolt/Rope/RopeCollision3D.h>
#include <cstdint>

namespace BECore {

    class ColliderComponent;
    class JointComponent;
    class PhysicsWorld3DComponent;

    struct PhysicsBodyRecord3D {
        RigidBodyComponent* component = nullptr;
        RigidBodyType type = RigidBodyType::Dynamic;  // as the structure was last read: a write of the type reads it again
        bool underMovingBody = false;                 // as the tree was when its structure was last read
        JPH::BodyID body;                             // invalid while Jolt has none
        PhysicsBodyInputs3D seen;                     // of the node, as last taken from it or written into it
        BodyPose3D pose;                              // of the body in metres, as last given to it or read from it
        RigidBodySettings applied;                    // the fields as the body last took them
        JPH::Vec3 ownVelocity = JPH::Vec3::sZero();   // with ownSpin: of a driven kinematic body, given back after the step
        JPH::Vec3 ownSpin = JPH::Vec3::sZero();
        Vector<JPH::ShapeRefC> shapes;                          // what the shape of the Jolt body is made of
        Vector<JPH::ShapeRefC> nextShapes;                      // the shapes of the colliders of this step, in the order of their records; scratch of the sync
        uint32_t nextSensors = 0;                               // the sensor colliders of this step that have a shape; scratch of the sync. A body with only these has an EmptyShape
        bool jointed = false;                                   // a joint names it, so with no collider it has an EmptyShape too
        PhysicsMaterial material;                               // of the first collider with a shape, which is the body's: Jolt keeps friction and restitution per body
        PhysicsBodyRefusal refused = PhysicsBodyRefusal::None;  // why there is no body, and that was logged
        bool massless = false;                                  // no shape has a density: the body gets a mass of 1 kg and no gravity, and is moved by what pushes it
        bool driven = false;                                    // carried to a target in this step
        bool wake = false;                                      // moved or reshaped from outside: what touches it wakes after the step
        bool reported = false;                                  // a value out of range was logged
        bool noRoom = false;                                    // Jolt has no room for another body, and that was logged
        bool current = false;                                   // scratch of an origin shift: the node said `seen` before anything moved
    };

    /// What the debug draw and the pick made of a collider while there is no world (`PhysicsColliderShapes3D`); a step reads none of it
    struct PhysicsColliderPreview3D {
        JPH::ShapeRefC shape;               // null where a step would make none
        ColliderPlacement3D placement;      // what the last try to make the shape was for
        PoolString modelPath;               // of the model that try took
        IntrusivePtr<ModelResource> model;  // of that path; null for none and for a file that did not load
        ColliderGround3D ground;            // the terrain that try took
        bool stale = true;                  // to be tried again whatever the placement says
    };

    struct PhysicsColliderRecord3D {
        ColliderComponent* component = nullptr;
        RigidBodyComponent* owner = nullptr;                // as the tree was when its structure was last read
        CharacterControllerComponent* character = nullptr;  // in place of an owner: of the character node it is on or below; read with `owner`
        JPH::ShapeRefC shape;                               // of a solid collider: null while it has none
        JPH::ShapeRefC sensorShape;                         // of a sensor: not in its body, which has no mass or response for it; null while it has none
        Vector<PhysicsVisitor3D> visitors;                  // what the sensor has in it, sorted by (body, shape)
        UniquePtr<ColliderTag3D> tag;                       // the user data of its leaf shape: made with the first shape and kept at its address while the record lives
        PhysicsMaterial material;                           // as last checked
        ColliderPlacement3D built;                          // with shape: what the last try to make the shape was for
        PoolString modelPath;                               // of the model that try took, empty for a shape of sizes: a change of it makes the shape anew
        ColliderGround3D ground;                            // the terrain that try took: a change of it makes the shape anew too
        bool stale = true;                                  // to be made again whatever its placement says
        bool reported = false;                              // what keeps it from being what was written was logged
        bool leftOutReported = false;                       // that it is no part of its character was logged
        PhysicsColliderPreview3D preview;
    };

    struct PhysicsJointRecord3D {
        JointComponent* component = nullptr;
        PhysicsJointTargets targets;            // as the tree was when its structure was last read
        PhysicsJointConstraints3D constraints;  // in the system while there is a joint; they hold pointers to its bodies, so they go before either does
        Optional<PhysicsJointFrames3D> made;    // what the joint was made of; empty while there is none
        JPH::BodyID bodyA;                      // the two the zero was taken between, invalid before the first joint
        JPH::BodyID bodyB;
        JPH::Quat reference = JPH::Quat::sIdentity();             // body B as body A saw it then: the zero of the joint, kept while the bodies are those two
        float measuredLength = 0.0f;                              // between the anchors then: the length of a distance joint that was given none
        PhysicsJointValues values;                                // of the fields as last checked
        PhysicsJointRefusal refused = PhysicsJointRefusal::None;  // why there is no joint, and that was logged
        bool stale = true;                                        // written since the fields were checked
        bool springIgnored = false;                               // the motor and the spring are both enabled, and that was logged
        bool collides = false;                                    // whether the joined two collide, as the filter last had it
    };

    /// A body named to KeepPhysicsPairsOf() whose pairs have not been moved yet
    struct PhysicsTakenBody3D {
        uint32_t id = 0;     // with the sequence number
        uint32_t order = 0;  // of its call among those that wait
    };

    /// What a PhysicsWorld3D holds
    struct PhysicsWorld3DState {
        Vector<PhysicsWorld3DComponent*> worlds;  // in the order they registered; the first one runs the world
        PhysicsRecords<PhysicsBodyRecord3D, true> bodies;
        PhysicsRecords<PhysicsColliderRecord3D, true> colliders;
        PhysicsRecords<PhysicsJointRecord3D, true> joints;
        PhysicsRecords<PhysicsCharacterRecord3D, true> characters;
        PhysicsRecords<PhysicsRopeRecord3D, true> ropes;
        uint32_t nextCharacterId = 1;       // Jolt's id of the next character the world makes
        uint32_t nextTagSerial = 0;         // of the next ColliderTag3D
        String pathSegment;                 // scratch of the paths of the joints and of the pins of ropes
        ModelShapeCache3D modelShapes;      // a restored shape never refers to it, so the order is free
        ModelShapeCache3D previewShapes;    // of the shapes made without a world, so that they leave the cooks of the steps alone
        PhysicsWireframe3D debugWireframe;  // kept for its storage
        PhysicsContactListener3D listener;  // before the world: the system holds a pointer to it, so it goes first
        JoltJointFilter jointFilter;        // before the world too: its bodies hold it
        JoltWorld world;
        PhysicsLayers layers;                          // cleared with the world
        Vector<UniquePtr<ColliderTag3D>> retiredTags;  // of removed colliders, whose shapes a body may hold until the next sync
        PhysicsWorld3DValues built;                    // of the built world: a change of one of them builds it anew
        PhysicsContactArrays contacts;                 // of the last step, by kind
        JPH::ShapeRefC emptyShape;                     // of the bodies that have sensors only, and of jointed ones with no collider
        Vector<PhysicsVisitor3D> pendingSensorEnds;    // visitors of sensors that were removed: ended by the next update of the sensors
        Vector<PhysicsVisitor3D> keptVisitors;         // scratch of the update of the sensors
        Vector<PhysicsSensorHit3D> sensorHits;         // scratch of the update of the sensors
        Vector<PhysicsQueryRawHit3D> queryHits;        // scratch of the queries
        NavSearch3D navSearch;                         // scratch of the search of a path
        uint32_t lastWalkSerial = 0;                   // of the walks of the characters
        RopeObstacles3D ropeObstacles;                 // scratch of the step of a rope
        PhysicsRopeSkinScratch3D ropeSkinScratch;      // of the joints a rope drives
        PhysicsRopePreview3D ropePreview;              // of the debug draw without a world
        Vector<PhysicsTouch3D> touching;               // the pairs of solid shapes in touch, sorted by key; changed only outside a step (FlushPhysicsPairs3D() before a read)
        Vector<PhysicsTouch3D> pendingEnds;            // pairs whose body was taken away or reshaped: ended by the next read of the contacts
        Vector<PhysicsTakenBody3D> takenBodies;        // sorted by id: bodies whose pairs have yet to go from touching to pendingEnds
        Vector<PhysicsRawContact3D> noted;             // scratch of the read of the contacts
        Vector<PhysicsRawContact3D> places;            // scratch of the read of the contacts
        Vector<PhysicsTouch3D> begun;                  // scratch of the read of the contacts
        Vector<uint32_t> movedCharacterBodies;         // scratch of the step of the characters: the inner bodies of those that moved
        uint64_t stepCount = 0;
        float stepMs = 0.0f;               // what the Jolt update of the last step took
        uint32_t threads = 0;              // PhysicsWorld3D::SetThreadCount()
        uint64_t seenMoveCount = 0;        // Scene::GetMoveCount() when the structure was last read
        bool jointFilterStale = false;     // a joint was made, removed or rewritten: the pairs that do not collide are gathered again
        bool broadPhaseStale = false;      // a world just built or shifted: the broad phase is put in order at the next step, once the bodies are made
        bool structureStale = true;        // bodies or colliders came, left or changed their type, a joint came, left or was repathed: who owns what is read again
        bool conflictReported = false;     // the scene has both kinds of world component, and that was logged
        bool updateErrorReported = false;  // Jolt dropped contacts of a step, and that was logged
        bool previewModelsAsked = false;   // a preview shape asked for a model since the previews were pruned
    };

}  // namespace BECore
