#include "JoltWorld.h"

#include <BECore/Profiler/Profiler.h>
#include <Jolt/Physics/Body/Body.h>
#include <Physics/Jolt/JoltRuntime.h>

namespace BECore {

    namespace {

        // What Jolt's pair and contact queues hold for each body of a busy world; a step that fills one drops the rest and says so
        constexpr uint32_t kPairsPerBody = 8;
        constexpr uint32_t kContactsPerBody = 4;
        // What a step's other arrays take for each contact (indices, island links, the island splitter's) and for each body (islands, split masks,
        // the sweeps of bullets), rounded up
        constexpr uint64_t kTempBytesPerContact = 32;
        constexpr uint64_t kTempBytesPerBody = 256;
        // For what does not follow the body limit (joints, characters, the parts of a cut step) and for alignment
        constexpr uint64_t kTempSpareBytes = 1024 * 1024;
        // 0: Jolt picks the number of body mutexes
        constexpr JPH::uint kAutoBodyMutexes = 0;

        // Jolt sizes the contact buffer of a step by the contact limit, not by what the scene holds
        JPH::uint TempBlockBytes(uint64_t bodies, uint64_t inFlightBodyPairs) {
            const uint64_t contacts = bodies * kContactsPerBody;
            const uint64_t bytes =
                contacts * (JPH::ContactConstraintManager::cMaxConstraintSize + kTempBytesPerContact) + inFlightBodyPairs * sizeof(JPH::BodyPair) + bodies * kTempBytesPerBody + kTempSpareBytes;
            return static_cast<JPH::uint>(eastl::min(bytes, uint64_t{std::numeric_limits<JPH::uint>::max()}));
        }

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
        _jobs = MakeUnique<JoltJobSystem>(pool);
        _system = MakeUnique<JPH::PhysicsSystem>();
        _system->Init(bodies, kAutoBodyMutexes, bodies * kPairsPerBody, bodies * kContactsPerBody, _broadPhaseLayers, _objectVsBroadPhase, _objectVsObject);
        _system->SetGravity(settings.gravity);
        // The block holds a step of a world within its limits; only what goes past it (many joints) comes from the heap
        _tempAllocator = MakeUnique<JPH::TempAllocatorImplWithMallocFallback>(TempBlockBytes(bodies, static_cast<uint64_t>(_system->GetPhysicsSettings().mMaxInFlightBodyPairs)));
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

    JPH::Body* JoltWorld::FindAddedBody(const JPH::BodyID& id) {
        JPH::Body* const body = id.IsInvalid() ? nullptr : _system->GetBodyLockInterfaceNoLock().TryGetBody(id);
        return body != nullptr && body->IsInBroadPhase() ? body : nullptr;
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
