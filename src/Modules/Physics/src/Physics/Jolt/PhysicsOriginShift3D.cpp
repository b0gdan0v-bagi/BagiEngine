#include "PhysicsOriginShift3D.h"

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyInterface.h>
// clang-format on
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/SceneNode.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Jolt/PhysicsPose3D.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>

namespace BECore {

    namespace {

        /// What `seen` of @p node is compared with; empty where a step would read none
        Optional<PhysicsBodyInputs3D> ReadNodeInputs(const SceneNode& node) {
            const TransformComponent* const transform = node.FindTransform();
            const Optional<PhysicsFrame3D> above = ComposeAbove3D(node);
            if (transform == nullptr || !above) {
                return {};
            }
            return ReadBodyInputs3D(*transform, *above);
        }

        bool SaysSeen(const SceneNode& node, const PhysicsBodyInputs3D& seen) {
            const Optional<PhysicsBodyInputs3D> inputs = ReadNodeInputs(node);
            return inputs && *inputs == seen;
        }

        /// Moves @p seen along with @p node. A current one is read anew, since the map composed from moved transforms does not lose the offset bit for bit;
        /// one with a write pending only moves, so the write is still found
        void MoveSeen(const SceneNode& node, PhysicsBodyInputs3D& seen, bool current, const Vec3& offset) {
            if (current) {
                if (const Optional<PhysicsBodyInputs3D> inputs = ReadNodeInputs(node)) {
                    seen = *inputs;
                    return;
                }
            }
            if (FindTransformAbove(node) == nullptr) {
                seen.position = seen.position - offset;
            } else {
                seen.above.position -= ToJolt(offset);
            }
        }

    }  // namespace

    void NotePhysicsOriginShift3D(PhysicsWorld3DState& state) {
        for (PhysicsBodyRecord3D& record : state.bodies.GetAll()) {
            if (!record.body.IsInvalid()) {
                record.current = SaysSeen(record.component->GetNode(), record.seen);
            }
        }
    }

    void ShiftPhysicsOrigin3D(PhysicsWorld3DState& state, const Vec3& offset) {
        const JPH::Vec3 metres = ToJolt(offset) / state.built.unitsPerMeter;
        JPH::BodyInterface& bodies = state.world.GetSystem().GetBodyInterfaceNoLock();
        for (PhysicsBodyRecord3D& record : state.bodies.GetAll()) {
            if (record.body.IsInvalid()) {
                continue;
            }
            // Never activated, so a sleeping body sleeps on, and the contact cache keeps its warm start since it holds bodies against each other
            bodies.SetPosition(record.body, bodies.GetPosition(record.body) - metres, JPH::EActivation::DontActivate);
            // Read back: the centre of mass rounds, and the write-back compares bits
            record.pose.position = bodies.GetPosition(record.body);
            MoveSeen(record.component->GetNode(), record.seen, record.current, offset);
        }
        for (PhysicsTouch3D& touch : state.touching) {
            touch.point = touch.point - offset;
        }
        // An end has no point
        for (const PhysicsContactKind kind : {PhysicsContactKind::BeginTouch, PhysicsContactKind::Hit}) {
            for (PhysicsContact& contact : state.contacts[static_cast<size_t>(kind)]) {
                contact.point = contact.point - offset;
            }
        }
        // The broad phase grew its boxes over both places of every body
        state.broadPhaseStale = true;
    }

}  // namespace BECore
