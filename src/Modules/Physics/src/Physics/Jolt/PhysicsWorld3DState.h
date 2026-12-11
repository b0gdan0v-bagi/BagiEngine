#pragma once

#include <BECore/Types/Types.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Jolt/JoltWorld.h>
#include <cstdint>

namespace BECore {

    class PhysicsWorld3DComponent;

    /// What a PhysicsWorld3D holds
    struct PhysicsWorld3DState {
        Vector<PhysicsWorld3DComponent*> worlds;  // in the order they registered; the first one runs the world
        JoltWorld world;
        PhysicsWorld3DValues built;  // of the built world: a change of one of them builds it anew
        uint64_t stepCount = 0;
        uint32_t threads = 0;              // PhysicsWorld3D::SetThreadCount()
        bool conflictReported = false;     // the scene has both kinds of world component, and that was logged
        bool updateErrorReported = false;  // Jolt dropped contacts of a step, and that was logged
    };

}  // namespace BECore
