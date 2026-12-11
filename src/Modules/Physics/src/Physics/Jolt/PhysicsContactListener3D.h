#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/ContactListener.h>
// clang-format on

namespace BECore {

    /**
     * @brief The contact listener of a 3D world (`Physics/Jolt/CLAUDE.md`, "3D world")
     *
     * Jolt calls it from several threads at once, so it reads and appends nothing of the scene: the layers and masks of the colliders are checked here,
     * per shape, on what the shapes carry (ColliderTag3D).
     */
    class PhysicsContactListener3D final : public JPH::ContactListener {
    public:
        /// Whether any collider has a layer or a mask; set between steps, never during one. Without any, every contact is accepted at once
        void SetLayersUsed(bool used) {
            _layersUsed = used;
        }

        JPH::ValidateResult OnContactValidate(const JPH::Body& body1, const JPH::Body& body2, JPH::RVec3Arg baseOffset, const JPH::CollideShapeResult& result) override;

    private:
        bool _layersUsed = false;
    };

}  // namespace BECore
