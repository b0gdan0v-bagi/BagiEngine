#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
// clang-format on
#include <cstdint>

namespace BECore {

    /// The object layers of a world: a body that never moves does not meet another one, and a moving one meets every other (layers and masks of
    /// the colliders are checked per shape by PhysicsContactListener3D)
    namespace JoltObjectLayers {

        inline constexpr JPH::ObjectLayer kNonMoving = 0;
        inline constexpr JPH::ObjectLayer kMoving = 1;
        inline constexpr JPH::uint kCount = 2;

    }  // namespace JoltObjectLayers

    /// One broad-phase layer for each object layer, so the static bodies sit in a tree of their own
    class JoltBroadPhaseLayers final : public JPH::BroadPhaseLayerInterface {
    public:
        JPH::uint GetNumBroadPhaseLayers() const override {
            return JoltObjectLayers::kCount;
        }

        JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override {
            return JPH::BroadPhaseLayer(static_cast<JPH::BroadPhaseLayer::Type>(layer));
        }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
        const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override {
            return static_cast<JPH::BroadPhaseLayer::Type>(layer) == JoltObjectLayers::kNonMoving ? "NonMoving" : "Moving";
        }
#endif
    };

    class JoltObjectVsBroadPhaseFilter final : public JPH::ObjectVsBroadPhaseLayerFilter {
    public:
        bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer broadPhaseLayer) const override {
            return layer == JoltObjectLayers::kMoving || static_cast<JPH::BroadPhaseLayer::Type>(broadPhaseLayer) == JoltObjectLayers::kMoving;
        }
    };

    class JoltObjectLayerPairFilter final : public JPH::ObjectLayerPairFilter {
    public:
        bool ShouldCollide(JPH::ObjectLayer first, JPH::ObjectLayer second) const override {
            return first == JoltObjectLayers::kMoving || second == JoltObjectLayers::kMoving;
        }
    };

}  // namespace BECore
