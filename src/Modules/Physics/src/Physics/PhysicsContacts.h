#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/NodeId.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Utils/EnumUtils.h>
#include <Events/EventBase.h>
#include <Physics/Components/ColliderComponent.h>
#include <cstdint>

namespace BECore {

    /// What happened between two shapes in a step; Hit is a touch that closed faster than `hitSpeedThreshold` of the world
    CORE_ENUM(PhysicsContactKind, uint8_t, BeginTouch, EndTouch, Hit, SensorBegin, SensorEnd)

    /// One of the two shapes of a contact. It holds its objects, so one that has left the tree can still be read; keep none past the scene
    struct PhysicsContactSide {
        IntrusivePtr<ColliderComponent> collider;
        IntrusivePtr<SceneNode> node;      // of the collider
        IntrusivePtr<SceneNode> bodyNode;  // of the RigidBodyComponent or CharacterControllerComponent whose body the shape was on
        bool sensor = false;               // the shape was one, whatever the collider says by now
    };

    /// For the sensor kinds `a` is the sensor and `b` what entered or left it; for the others the order says nothing
    struct PhysicsContact {
        PhysicsContactSide a;
        PhysicsContactSide b;
        Vec3 point;                  // in scene units; BeginTouch and Hit only
        Vec3 normal;                 // from a to b; BeginTouch and Hit only
        float approachSpeed = 0.0f;  // in scene units per second; Hit only
    };

    /**
     * @brief A contact of a collider that has `reportContacts` on, sent after the step that saw it (`Physics/CLAUDE.md`, "Contacts")
     *
     * One channel for every collider of every scene: a subscriber filters on `self`. `other` may have left the tree already.
     */
    struct PhysicsContactEvent : EventBase<PhysicsContactEvent> {
        PhysicsContactEvent(PhysicsContactKind kind, const PhysicsContactSide& self, const PhysicsContactSide& other, const Vec3& point, const Vec3& normal, float approachSpeed)
            : kind(kind), self(self), other(other), point(point), normal(normal), approachSpeed(approachSpeed) {}

        PhysicsContactKind kind;
        PhysicsContactSide self;
        PhysicsContactSide other;
        Vec3 point;           // as in PhysicsContact
        Vec3 normal;          // from self to other
        float approachSpeed;  // as in PhysicsContact
    };

    /**
     * @brief A begin or an end of a touch of a collider that has `reportContacts` on, with nodes for its sides: what scripts and data hear (`Physics/CLAUDE.md`, "Contacts")
     *
     * One channel for every collider of every scene: a listener filters on `node`. At the end of a touch `other` and `otherBody` may have left the tree already.
     */
    struct TouchEvent : EventBase<TouchEvent> {
        BE_EVENT(TouchEvent)
        BE_REFLECT_FIELD NodeId node;       ///< of the collider that is told
        BE_REFLECT_FIELD NodeId other;      ///< of the other collider
        BE_REFLECT_FIELD NodeId body;       ///< of the body the shape of `node` is on
        BE_REFLECT_FIELD NodeId otherBody;  ///< of the body of `other`
        BE_REFLECT_FIELD bool began;        ///< false at the end of the touch
        BE_REFLECT_FIELD bool sensor;       ///< one of the two shapes is a sensor

        TouchEvent(const PhysicsContactSide& self, const PhysicsContactSide& touched, bool began, bool sensor)
            : node(self.node->GetNodeId()), other(touched.node->GetNodeId()), body(self.bodyNode->GetNodeId()), otherBody(touched.bodyNode->GetNodeId()), began(began), sensor(sensor) {}
    };

}  // namespace BECore
