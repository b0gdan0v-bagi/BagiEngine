#pragma once

// Test scaffolding: the smallest Jolt world that steps (upstream's HelloWorld), not the engine's world
// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>
// clang-format on
#include <BECore/Memory/Immortal.h>
#include <BECore/Types/Types.h>
#include <Physics/Jolt/JoltJobSystem.h>
#include <Physics/Jolt/JoltRuntime.h>

namespace BECore::Tests {

    namespace JoltLayers {

        inline constexpr JPH::ObjectLayer kNonMoving = 0;
        inline constexpr JPH::ObjectLayer kMoving = 1;
        inline constexpr JPH::uint kCount = 2;

    }  // namespace JoltLayers

    /// What a world needs once per process: Jolt's type registry. Never undone, since a world may outlive a case
    inline void EnsureJoltTypes() {
        struct Types {
            Types() {
                JoltRuntime::Install();
                JPH::Factory::sInstance = new JPH::Factory();
                JPH::RegisterTypes();
            }
        };
        static const Immortal<Types> types;
    }

    /// A Jolt world stepped by a JoltJobSystem it does not own: a floor, spheres and boxes, and the poses of its bodies as bits
    class JoltTestWorld {
    public:
        static constexpr float kTimeStep = 1.0f / 60.0f;
        static constexpr float kFloorTop = 0.0f;
        static constexpr float kSphereRadius = 0.5f;
        static constexpr float kBoxHalfExtent = 0.5f;

        explicit JoltTestWorld(JoltJobSystem& jobs) : _jobs(jobs), _tempAllocator(kTempBytes) {
            EnsureJoltTypes();
            _system.Init(kMaxBodies, 0, kMaxBodyPairs, kMaxContactConstraints, _broadPhaseLayers, _objectVsBroadPhase, _objectVsObject);
        }
        JoltTestWorld(const JoltTestWorld&) = delete;
        JoltTestWorld& operator=(const JoltTestWorld&) = delete;

        void AddFloor() {
            JPH::BodyCreationSettings settings(new JPH::BoxShape(JPH::Vec3(kFloorHalfWidth, kFloorHalfHeight, kFloorHalfWidth)), JPH::RVec3(0.0f, kFloorTop - kFloorHalfHeight, 0.0f),
                                               JPH::Quat::sIdentity(), JPH::EMotionType::Static, JoltLayers::kNonMoving);
            const JPH::BodyID id = _system.GetBodyInterface().CreateAndAddBody(settings, JPH::EActivation::DontActivate);
            _bodies.push_back(id);
        }

        JPH::BodyID AddSphere(float x, float y, float z) {
            JPH::BodyCreationSettings settings(new JPH::SphereShape(kSphereRadius), JPH::RVec3(x, y, z), JPH::Quat::sIdentity(), JPH::EMotionType::Dynamic, JoltLayers::kMoving);
            return AddDynamic(settings);
        }

        JPH::BodyID AddBox(float x, float y, float z) {
            JPH::BodyCreationSettings settings(new JPH::BoxShape(JPH::Vec3::sReplicate(kBoxHalfExtent)), JPH::RVec3(x, y, z), JPH::Quat::sIdentity(), JPH::EMotionType::Dynamic, JoltLayers::kMoving);
            return AddDynamic(settings);
        }

        /// A world that sleeps stops creating jobs once it rests: a measurement of steady steps wants every step to do the work
        void SetAllowSleeping(bool allow) {
            JPH::PhysicsSettings settings = _system.GetPhysicsSettings();
            settings.mAllowSleeping = allow;
            _system.SetPhysicsSettings(settings);
        }

        void Step(int steps = 1) {
            for (int i = 0; i < steps; ++i) {
                _system.Update(kTimeStep, 1, &_tempAllocator, &_jobs);
            }
        }

        [[nodiscard]] JPH::Vec3 GetPosition(JPH::BodyID id) const {
            return JPH::Vec3(_system.GetBodyInterface().GetPosition(id));
        }

        [[nodiscard]] JPH::Vec3 GetLinearVelocity(JPH::BodyID id) const {
            return _system.GetBodyInterface().GetLinearVelocity(id);
        }

        /// Position and rotation of every body, in the order they were added: what a bit-for-bit comparison reads
        [[nodiscard]] Vector<float> GetPoses() const {
            Vector<float> poses;
            poses.reserve(_bodies.size() * kPoseFloats);
            const JPH::BodyInterface& bodies = _system.GetBodyInterface();
            for (const JPH::BodyID id : _bodies) {
                const JPH::Vec3 position(bodies.GetPosition(id));
                const JPH::Quat rotation = bodies.GetRotation(id);
                for (const float value : {position.GetX(), position.GetY(), position.GetZ(), rotation.GetX(), rotation.GetY(), rotation.GetZ(), rotation.GetW()}) {
                    poses.push_back(value);
                }
            }
            return poses;
        }

        static constexpr size_t kPoseFloats = 7;

    private:
        class ObjectLayerPairs final : public JPH::ObjectLayerPairFilter {
        public:
            bool ShouldCollide(JPH::ObjectLayer first, JPH::ObjectLayer second) const override {
                return first == JoltLayers::kMoving || second == JoltLayers::kMoving;
            }
        };

        class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface {
        public:
            JPH::uint GetNumBroadPhaseLayers() const override {
                return JoltLayers::kCount;
            }
            JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override {
                return JPH::BroadPhaseLayer(static_cast<JPH::BroadPhaseLayer::Type>(layer));
            }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
            const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer) const override {
                return "layer";
            }
#endif
        };

        class ObjectVsBroadPhase final : public JPH::ObjectVsBroadPhaseLayerFilter {
        public:
            bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer broadPhaseLayer) const override {
                return layer == JoltLayers::kMoving || static_cast<JPH::BroadPhaseLayer::Type>(broadPhaseLayer) == JoltLayers::kMoving;
            }
        };

        static constexpr JPH::uint kMaxBodies = 1024;
        static constexpr JPH::uint kMaxBodyPairs = 4096;
        static constexpr JPH::uint kMaxContactConstraints = 4096;
        static constexpr JPH::uint kTempBytes = 4 * 1024 * 1024;
        static constexpr float kFloorHalfWidth = 100.0f;
        static constexpr float kFloorHalfHeight = 1.0f;

        JPH::BodyID AddDynamic(const JPH::BodyCreationSettings& settings) {
            const JPH::BodyID id = _system.GetBodyInterface().CreateAndAddBody(settings, JPH::EActivation::Activate);
            _bodies.push_back(id);
            return id;
        }

        JoltJobSystem& _jobs;
        JPH::TempAllocatorImpl _tempAllocator;
        ObjectLayerPairs _objectVsObject;
        BroadPhaseLayers _broadPhaseLayers;
        ObjectVsBroadPhase _objectVsBroadPhase;
        JPH::PhysicsSystem _system;
        Vector<JPH::BodyID> _bodies;
    };

}  // namespace BECore::Tests
