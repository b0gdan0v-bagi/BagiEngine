#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/RefCounted/IntrusivePtr.h>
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

}  // namespace BECore
