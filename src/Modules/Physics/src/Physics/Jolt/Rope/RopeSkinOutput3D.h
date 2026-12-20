#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Math/Quat.h>
#include <Jolt/Math/Vec3.h>
// clang-format on
#include <BECore/Model/ModelPose.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <cstdint>

/**
 * @file RopeSkinOutput3D.h
 * @brief The joints of a skinned mesh that a rope drives: which they are and what their pose takes from it (`CLAUDE.md` of this folder)
 */

namespace BECore {

    class Scene;
    class SceneNode;
    struct PhysicsWorld3DState;

    /// The chain of joints of a rope, as the model of its node had it when the rope was laid
    struct PhysicsRopeSkin3D {
        Vector<PoolString> joints;        // the field as laid; empty for a rope that drives none
        Vector<int32_t> particleOf;       // per node of the model: the particle it takes, -1 for a node the rope leaves alone
        Vector<JPH::Vec3> restPositions;  // of the joints in the space of the model, from start to end
        Vector<JPH::Quat> restRotations;  // as restPositions
        uint32_t loadCount = 0;           // of the ModelRendererComponent
    };

    /// What a bind and a write work in, kept for its storage
    struct PhysicsRopeSkinScratch3D {
        ModelPose pose;
        Vector<Mat4> matrices;
        Vector<JPH::Vec3> places;  // of the joints in the space of the model
        Vector<JPH::Quat> turns;   // as places
    };

    /// Reads into @p skin the chain that @p joints name on the model of @p node; false where they name none, which leaves @p skin of no use
    [[nodiscard]] bool BindRopeSkin3D(const SceneNode& node, Span<const PoolString> joints, PhysicsRopeSkin3D& skin, PhysicsRopeSkinScratch3D& scratch);

    /// Puts the joints of every hanging rope on it, its pinned ends on the places their pins name now; the simulation is not touched
    void WritePhysicsRopeSkins3D(PhysicsWorld3DState& state, Scene& scene);

}  // namespace BECore
