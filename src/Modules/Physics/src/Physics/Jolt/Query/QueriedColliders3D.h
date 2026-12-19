#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/PhysicsSystem.h>
// clang-format on
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Jolt/ColliderTag3D.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>
#include <Physics/PhysicsQueries3D.h>
#include <cstdint>

namespace BECore {

    /// Which shapes of a built world whoever asks it meets: those of a collider that is still there, switched on and in a wanted layer
    class QueriedColliders3D {
    public:
        QueriedColliders3D(const PhysicsWorld3DState& state, Span<const PoolString> layers)
            : _bodies(state.world.GetSystem().GetBodyLockInterfaceNoLock()), _layers(state.layers.FindMask(layers)), _anyLayer(layers.empty()) {}

        /// Null for a shape that is not met
        [[nodiscard]] ColliderComponent* Find(const JPH::BodyID& body, const JPH::SubShapeID& sub) const {
            const JPH::Body* const found = _bodies.TryGetBody(body);
            const ColliderTag3D* const tag = found != nullptr ? FindColliderTag3D(*found, sub) : nullptr;
            if (tag == nullptr || tag->collider == nullptr || !tag->collider->IsEnabled() || (!_anyLayer && (tag->category & _layers) == 0)) {
                return nullptr;
            }
            return tag->collider;
        }

    private:
        const JPH::BodyLockInterface& _bodies;
        uint64_t _layers = 0;
        bool _anyLayer = false;
    };

}  // namespace BECore
