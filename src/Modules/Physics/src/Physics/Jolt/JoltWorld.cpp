#include "JoltWorld.h"

#include <BECore/Profiler/Profiler.h>
#include <Physics/Jolt/JoltRuntime.h>

namespace BECore {

    namespace {

        // What Jolt's pair and contact queues hold for each body of a busy world; a step that fills one drops the rest and says so
        constexpr uint32_t kPairsPerBody = 8;
        constexpr uint32_t kContactsPerBody = 4;
        // The block Jolt's step takes its temporary arrays from; a step that needs more falls back to the heap
        constexpr uint32_t kTempBytes = 10 * 1024 * 1024;
        // 0: Jolt picks the number of body mutexes
        constexpr JPH::uint kAutoBodyMutexes = 0;

    }  // namespace

    JoltWorld::~JoltWorld() {
        Reset();
    }

    void JoltWorld::Build(const JoltWorldSettings& settings) {
        Reset();
        JoltRuntime::EnsureTypes();
        const uint32_t bodies = eastl::clamp(settings.maxBodies, uint32_t{1}, uint32_t{JPH::PhysicsSystem::cMaxBodiesLimit});
        ThreadPool* const pool = settings.threads > 1 ? settings.pool : nullptr;
        _collisionSteps = eastl::max(settings.collisionSteps, 1);
        _tempAllocator = MakeUnique<JPH::TempAllocatorImplWithMallocFallback>(kTempBytes);
        _jobs = MakeUnique<JoltJobSystem>(pool);
        _system = MakeUnique<JPH::PhysicsSystem>();
        _system->Init(bodies, kAutoBodyMutexes, bodies * kPairsPerBody, bodies * kContactsPerBody, _broadPhaseLayers, _objectVsBroadPhase, _objectVsObject);
        _system->SetGravity(settings.gravity);
    }

    void JoltWorld::Reset() {
        _system.reset();
        _jobs.reset();
        _tempAllocator.reset();
    }

    JPH::EPhysicsUpdateError JoltWorld::Step(float deltaTime) {
        BE_PROFILE_SCOPE("JPH::PhysicsSystem::Update");
        return _system->Update(deltaTime, _collisionSteps, _tempAllocator.get(), _jobs.get());
    }

    JPH::TempAllocator& JoltWorld::GetTempAllocator() const {
        return *_tempAllocator;
    }

    void JoltWorld::SetGravity(const JPH::Vec3& gravity) {
        _system->SetGravity(gravity);
    }

    uint32_t JoltWorld::GetThreadCount() const {
        return _jobs != nullptr ? static_cast<uint32_t>(_jobs->GetMaxConcurrency()) : 0;
    }

    JPH::PhysicsSystem& JoltWorld::GetSystem() {
        return *_system;
    }

    const JPH::PhysicsSystem& JoltWorld::GetSystem() const {
        return *_system;
    }

}  // namespace BECore
