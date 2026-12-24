#include "PhysicsContactSend.h"

#include <BECore/Scene/SceneNode.h>
#include <Events/InputEvents.h>
#include <Generated/PhysicsContacts.gen.hpp>
#include <Physics/Components/ColliderComponent.h>

namespace BECore {

    namespace {

        /// Ends ahead of begins, so that what counts its touches stays right when a shape that was made anew ends and begins one in one step
        constexpr Array kSendOrder{PhysicsContactKind::EndTouch, PhysicsContactKind::SensorEnd, PhysicsContactKind::BeginTouch, PhysicsContactKind::SensorBegin, PhysicsContactKind::Hit};
        static_assert(kSendOrder.size() == EnumUtils<PhysicsContactKind>::Count());

        /// Whether the collider of @p side may still send anything for its contacts, the event and the actions alike
        bool IsListening(const PhysicsContactSide& side) {
            const ColliderComponent& collider = *side.collider;
            // A component keeps its node in a subtree that was removed, so the node is asked whether it is still in the tree
            return collider.IsEnabled() && collider.TryGetNode() == side.node.Get() && side.node->TryGetScene() != nullptr;
        }

        /// The action @p collider names for a contact of @p kind, empty for none
        PoolString FindAction(const ColliderComponent& collider, PhysicsContactKind kind, float approachSpeed) {
            switch (kind) {
                case PhysicsContactKind::BeginTouch:
                case PhysicsContactKind::SensorBegin:
                    return collider.GetEnterAction();
                case PhysicsContactKind::EndTouch:
                case PhysicsContactKind::SensorEnd:
                    return collider.GetExitAction();
                case PhysicsContactKind::Hit:
                    // A minimum that is not a number fails the comparison, so nothing fires
                    return approachSpeed >= collider.GetHitActionMinSpeed() ? collider.GetHitAction() : PoolString{};
            }
            return {};
        }

        bool WantsContact(const ColliderComponent& collider, PhysicsContactKind kind, float approachSpeed) {
            return collider.ReportsContacts() || !FindAction(collider, kind, approachSpeed).Empty();
        }

        /// The events of @p self, then its action. A handler of any may remove anything, so the side is asked again before each send
        void SendToSide(FunctionRef<bool()> current, PhysicsContactKind kind, const PhysicsContactSide& self, const PhysicsContactSide& other, const Vec3& point, const Vec3& normal,
                        float approachSpeed) {
            if (current() && self.collider->ReportsContacts() && IsListening(self)) {
                PhysicsContactEvent::Emit(kind, self, other, point, normal, approachSpeed);
            }
            // A hit comes with the begin of its touch and is none of its own
            if (kind != PhysicsContactKind::Hit && current() && self.collider->ReportsContacts() && IsListening(self)) {
                const bool began = kind == PhysicsContactKind::BeginTouch || kind == PhysicsContactKind::SensorBegin;
                const bool sensor = kind == PhysicsContactKind::SensorBegin || kind == PhysicsContactKind::SensorEnd;
                TouchEvent::Emit(self, other, began, sensor);
            }
            if (!current() || !IsListening(self)) {
                return;
            }
            const PoolString action = FindAction(*self.collider, kind, approachSpeed);
            if (!action.Empty()) {
                InputEvents::ActionEvent::Emit(action, other.bodyNode->GetName(), self.collider->GetNode().GetNodeId());
            }
        }

    }  // namespace

    void SendPhysicsContacts(const PhysicsContactArrays& all, FunctionRef<bool()> current) {
        for (const PhysicsContactKind kind : kSendOrder) {
            const bool sensorKind = kind == PhysicsContactKind::SensorBegin || kind == PhysicsContactKind::SensorEnd;
            const Vector<PhysicsContact>& contacts = all[static_cast<size_t>(kind)];
            for (size_t i = 0; current() && i < contacts.size(); ++i) {
                if (!WantsContact(*contacts[i].a.collider, kind, contacts[i].approachSpeed) && !WantsContact(*contacts[i].b.collider, kind, contacts[i].approachSpeed)) {
                    continue;
                }
                // A copy: a handler may empty the arrays while an event is out
                const PhysicsContact contact = contacts[i];
                SendToSide(current, kind, contact.a, contact.b, contact.point, contact.normal, contact.approachSpeed);
                // A sensor that sees a sensor is seen by it too, in an entry of its own, which is where the second one is told
                if (!(sensorKind && contact.b.sensor)) {
                    const Vec3 normal{-contact.normal.x, -contact.normal.y, -contact.normal.z};
                    SendToSide(current, kind, contact.b, contact.a, contact.point, normal, contact.approachSpeed);
                }
            }
        }
    }

}  // namespace BECore
