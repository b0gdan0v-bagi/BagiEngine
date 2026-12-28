#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/PhysicsSystem.h>
// clang-format on
#include <BECore/Types/Types.h>
#include <Physics/Jolt/JoltJobSystem.h>
#include <Physics/Jolt/JoltLayers.h>
#include <TaskSystem/ThreadPool.h>
#include <cstdint>

namespace BECore {

    /// What a JoltWorld is built from; lengths in metres
    struct JoltWorldSettings {
        uint32_t maxBodies = 10240;  // Jolt reserves its body table for this many at once
        int collisionSteps = 1;      // the parts one Step is cut into
        /// How many threads a step may use, the stepping one included. The job system runs on @p pool with all of its workers or none: 0 and 1 ask for
        /// none
        uint32_t threads = 0;
        ThreadPool* pool = nullptr;  // must outlive the world
        JPH::Vec3 gravity{0.0f, -9.81f, 0.0f};
    };

    /**
     * @brief A Jolt PhysicsSystem with the job system and the temp allocator it steps with, for the world of a scene (`Physics/Jolt/CLAUDE.md`)
     *
     * It knows no component: the bodies are made and read through GetBodyInterface(). Jolt's headers, so for the sources of this module and its tests only.
     */
    class JoltWorld {
    public:
        JoltWorld() = default;
        /// Destroys the system before the job system and the allocator it stepped with
        ~JoltWorld();
        JoltWorld(const JoltWorld&) = delete;
        JoltWorld& operator=(const JoltWorld&) = delete;

        /// Makes the world, the one it had given up first; types and hooks of Jolt are made when they are not
        void Build(const JoltWorldSettings& settings);
        /// Gives the world up; the body table and the bodies go with it
        void Reset();

        [[nodiscard]] bool IsBuilt() const {
            return _system != nullptr;
        }

        /// One fixed step. Anything but None means Jolt dropped what it had no room for (contacts or pairs): a world of more bodies than maxBodies
        /// asked for would show it
        JPH::EPhysicsUpdateError Step(float deltaTime);

        /// The block a step and the characters take their temporary arrays from; requires a built world
        [[nodiscard]] JPH::TempAllocator& GetTempAllocator() const;

        /// The body @p id names while it is part of the simulation; null for one that is gone or switched off. Requires a built world
        [[nodiscard]] JPH::Body* FindAddedBody(const JPH::BodyID& id);

        /// Jolt's own gravity, in metres per second squared
        void SetGravity(const JPH::Vec3& gravity);

        /// The threads a step uses: the pool's workers and the stepping one, 1 without workers; 0 while not built
        [[nodiscard]] uint32_t GetThreadCount() const;

        /// Both require a built world
        [[nodiscard]] JPH::PhysicsSystem& GetSystem();
        [[nodiscard]] const JPH::PhysicsSystem& GetSystem() const;

    private:
        // Jolt keeps pointers to the layers, so they stay with the system
        JoltBroadPhaseLayers _broadPhaseLayers;
        JoltObjectVsBroadPhaseFilter _objectVsBroadPhase;
        JoltObjectLayerPairFilter _objectVsObject;
        UniquePtr<JPH::TempAllocator> _tempAllocator;
        UniquePtr<JoltJobSystem> _jobs;
        UniquePtr<JPH::PhysicsSystem> _system;
        int _collisionSteps = 1;
    };

}  // namespace BECore
