// The Jolt world of the engine (JoltWorld): what it holds of Jolt for a scene, and that its steps give the same bits whatever runs them.

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
// clang-format on
#include <Physics/Jolt/JoltRuntime.h>
#include <Physics/Jolt/JoltWorld.h>
#include <TaskSystem/ThreadPool.h>
#include <cstring>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kStepSeconds = 1.0f / 60.0f;
        constexpr float kRadius = 0.5f;
        constexpr float kHalfBox = 0.5f;
        constexpr float kFloorHalfHeight = 1.0f;
        constexpr float kFloorHalfWidth = 50.0f;
        constexpr float kDropHeight = 4.0f;
        constexpr float kRestTolerance = 0.05f;
        constexpr float kRestSpeed = 0.05f;
        constexpr int kSettleSteps = 240;
        constexpr int kSceneSteps = 120;
        constexpr int kBoxes = 10;
        constexpr int kSpheres = 5;
        constexpr float kBoxSkew = 0.04f;
        constexpr size_t kWorkers = 2;
        constexpr size_t kMoreWorkers = 4;
        constexpr size_t kPoseFloats = 7;

        UniquePtr<ThreadPool> MakeTestPool(size_t workers) {
#if BE_SINGLE_THREAD
            return MakeUnique<ThreadPool>(ThreadPool::InlineTag{});
#else
            return MakeUnique<ThreadPool>(workers);
#endif
        }

        JoltWorldSettings SettingsOn(ThreadPool* pool) {
            JoltWorldSettings settings;
            settings.maxBodies = 256;
            settings.pool = pool;
            settings.threads = pool != nullptr ? static_cast<uint32_t>(pool->GetThreadCount()) + 1 : 1;
            return settings;
        }

        JPH::BodyID AddBody(JoltWorld& world, JPH::ShapeRefC shape, JPH::RVec3 position, JPH::EMotionType type) {
            const JPH::ObjectLayer layer = type == JPH::EMotionType::Static ? JoltObjectLayers::kNonMoving : JoltObjectLayers::kMoving;
            const JPH::BodyCreationSettings settings(eastl::move(shape), position, JPH::Quat::sIdentity(), type, layer);
            return world.GetSystem().GetBodyInterface().CreateAndAddBody(settings, JPH::EActivation::Activate);
        }

        void AddFloor(JoltWorld& world) {
            AddBody(world, new JPH::BoxShape(JPH::Vec3(kFloorHalfWidth, kFloorHalfHeight, kFloorHalfWidth)), JPH::RVec3(0.0f, -kFloorHalfHeight, 0.0f), JPH::EMotionType::Static);
        }

        void StepMany(JoltWorld& world, int steps) {
            for (int i = 0; i < steps; ++i) {
                ASSERT_EQ(world.Step(kStepSeconds), JPH::EPhysicsUpdateError::None);
            }
        }

        /// A skewed stack of boxes with spheres dropped on it: a difference in the order of the work shows in the bits
        Vector<float> StepScene(const JoltWorldSettings& settings) {
            JoltWorld world;
            world.Build(settings);
            AddFloor(world);
            Vector<JPH::BodyID> bodies;
            for (int i = 0; i < kBoxes; ++i) {
                bodies.push_back(AddBody(world, new JPH::BoxShape(JPH::Vec3::sReplicate(kHalfBox)),
                                         JPH::RVec3(kBoxSkew * static_cast<float>(i % 3), kHalfBox + 2.0f * kHalfBox * static_cast<float>(i), 0.0f), JPH::EMotionType::Dynamic));
            }
            for (int i = 0; i < kSpheres; ++i) {
                bodies.push_back(AddBody(world, new JPH::SphereShape(kRadius), JPH::RVec3(-1.0f + 0.5f * static_cast<float>(i), 14.0f + 2.0f * static_cast<float>(i), 0.1f * static_cast<float>(i)),
                                         JPH::EMotionType::Dynamic));
            }
            StepMany(world, kSceneSteps);

            Vector<float> poses;
            const JPH::BodyInterface& bodyInterface = world.GetSystem().GetBodyInterface();
            for (const JPH::BodyID id : bodies) {
                const JPH::Vec3 position(bodyInterface.GetPosition(id));
                const JPH::Quat rotation = bodyInterface.GetRotation(id);
                for (const float value : {position.GetX(), position.GetY(), position.GetZ(), rotation.GetX(), rotation.GetY(), rotation.GetZ(), rotation.GetW()}) {
                    poses.push_back(value);
                }
            }
            return poses;
        }

        bool SameBits(const Vector<float>& first, const Vector<float>& second) {
            return first.size() == second.size() && std::memcmp(first.data(), second.data(), first.size() * sizeof(float)) == 0;
        }

    }  // namespace

    TEST(JoltWorldTest, ASphereFallsUnderGravityAndComesToRestOnAStaticBox) {
        JoltWorld world;
        world.Build(SettingsOn(nullptr));
        AddFloor(world);
        const JPH::BodyID sphere = AddBody(world, new JPH::SphereShape(kRadius), JPH::RVec3(0.0f, kDropHeight, 0.0f), JPH::EMotionType::Dynamic);
        const JPH::BodyInterface& bodies = world.GetSystem().GetBodyInterface();

        StepMany(world, 1);
        EXPECT_LT(bodies.GetPosition(sphere).GetY(), kDropHeight);
        EXPECT_LT(bodies.GetLinearVelocity(sphere).GetY(), 0.0f);

        StepMany(world, kSettleSteps);
        EXPECT_NEAR(bodies.GetPosition(sphere).GetY(), kRadius, kRestTolerance);
        EXPECT_NEAR(bodies.GetPosition(sphere).GetX(), 0.0f, kRestTolerance);
        EXPECT_LT(bodies.GetLinearVelocity(sphere).Length(), kRestSpeed);
    }

    TEST(JoltWorldTest, GravityOfTheSettingsIsInMetresAndSetGravityChangesTheWorldAsItIs) {
        JoltWorldSettings settings = SettingsOn(nullptr);
        settings.gravity = JPH::Vec3(0.0f, 0.0f, -10.0f);
        JoltWorld world;
        world.Build(settings);
        // Jolt's body has linear damping of its own, which would eat the speed
        JPH::BodyCreationSettings body(new JPH::SphereShape(kRadius), JPH::RVec3(0.0f, 0.0f, 0.0f), JPH::Quat::sIdentity(), JPH::EMotionType::Dynamic, JoltObjectLayers::kMoving);
        body.mLinearDamping = 0.0f;
        const JPH::BodyID ball = world.GetSystem().GetBodyInterface().CreateAndAddBody(body, JPH::EActivation::Activate);
        StepMany(world, 60);
        EXPECT_NEAR(world.GetSystem().GetBodyInterface().GetLinearVelocity(ball).GetZ(), -10.0f, 0.2f);

        world.SetGravity(JPH::Vec3::sZero());
        const float speed = world.GetSystem().GetBodyInterface().GetLinearVelocity(ball).GetZ();
        StepMany(world, 60);
        EXPECT_NEAR(world.GetSystem().GetBodyInterface().GetLinearVelocity(ball).GetZ(), speed, 1.0e-4f);
    }

    TEST(JoltWorldTest, TheSameStepsGiveTheSameBitsWithNoPoolAndWithWorkers) {
        const Vector<float> inlinePoses = StepScene(SettingsOn(nullptr));
        ASSERT_EQ(inlinePoses.size(), static_cast<size_t>(kBoxes + kSpheres) * kPoseFloats);
        // The scene moved: equal bits are not equal rest
        EXPECT_LT(inlinePoses[inlinePoses.size() - kPoseFloats + 1], 14.0f + 2.0f * kSpheres);

        for (const size_t workers : {kWorkers, kMoreWorkers}) {
            const UniquePtr<ThreadPool> pool = MakeTestPool(workers);
            for (int run = 0; run < 2; ++run) {
                EXPECT_TRUE(SameBits(StepScene(SettingsOn(pool.get())), inlinePoses)) << workers << " workers, run " << run;
            }
        }
    }

    TEST(JoltWorldTest, ThreadsBelowTwoStepOnTheCallingThreadAndMoreUseThePool) {
        const UniquePtr<ThreadPool> pool = MakeTestPool(kWorkers);
        JoltWorld world;
        EXPECT_EQ(world.GetThreadCount(), 0u);

        JoltWorldSettings settings = SettingsOn(pool.get());
        settings.threads = 1;
        world.Build(settings);
        EXPECT_EQ(world.GetThreadCount(), 1u);

        settings.threads = 3;
        world.Build(settings);
        EXPECT_EQ(world.GetThreadCount(), static_cast<uint32_t>(pool->GetThreadCount()) + 1);

        world.Reset();
        EXPECT_FALSE(world.IsBuilt());
        EXPECT_EQ(world.GetThreadCount(), 0u);
    }

    TEST(JoltWorldTest, AWorldBuiltAgainAndTwoWorldsAtOnceKeepTheirOwnBodies) {
        JoltWorld first;
        first.Build(SettingsOn(nullptr));
        AddFloor(first);
        EXPECT_EQ(first.GetSystem().GetNumBodies(), 1u);

        JoltWorld second;
        second.Build(SettingsOn(nullptr));
        EXPECT_EQ(second.GetSystem().GetNumBodies(), 0u);

        // Built again, it starts empty
        first.Build(SettingsOn(nullptr));
        EXPECT_EQ(first.GetSystem().GetNumBodies(), 0u);
        AddFloor(first);
        StepMany(first, 2);
        EXPECT_EQ(first.GetSystem().GetNumBodies(), 1u);
    }

    TEST(JoltWorldTest, ASteadyStepOfADefaultWorldTakesNoLargeBlockThroughTheHook) {
        constexpr int kMeasuredSteps = 10;
        constexpr int kFewBoxes = 4;
        // Far below the contact buffer a step takes when the world's temp block is too small for it
        constexpr uint64_t kBytesBound = 1024 * 1024;
        JoltWorld world;
        world.Build(JoltWorldSettings{});
        AddFloor(world);
        for (int i = 0; i < kFewBoxes; ++i) {
            AddBody(world, new JPH::BoxShape(JPH::Vec3::sReplicate(kHalfBox)), JPH::RVec3(3.0f * static_cast<float>(i), kHalfBox, 0.0f), JPH::EMotionType::Dynamic);
        }
        StepMany(world, 1);
        const uint64_t before = JoltRuntime::GetMemoryStats().allocatedBytes;
        StepMany(world, kMeasuredSteps);
        EXPECT_LT(JoltRuntime::GetMemoryStats().allocatedBytes - before, kBytesBound);
    }

    TEST(JoltWorldTest, TheTempBlockOfASmallWorldHoldsAStepOfADensePile) {
        constexpr uint32_t kMaxBodies = 1024;
        constexpr int kSide = 5;
        constexpr int kLayers = 4;
        // Below the smallest array of a step that does not shrink with the world, its body pairs
        constexpr uint64_t kBytesPerStepBound = 64 * 1024;
        JoltWorldSettings settings;
        settings.maxBodies = kMaxBodies;
        JoltWorld world;
        world.Build(settings);
        AddFloor(world);
        // Touching boxes are one island, large enough for Jolt to split it; a few of them sweep their motion
        for (int i = 0; i < kSide * kSide * kLayers; ++i) {
            const JPH::RVec3 position(2.0f * kHalfBox * static_cast<float>(i % kSide), kHalfBox + 2.0f * kHalfBox * static_cast<float>(i / (kSide * kSide)),
                                      2.0f * kHalfBox * static_cast<float>(i / kSide % kSide));
            JPH::BodyCreationSettings body(new JPH::BoxShape(JPH::Vec3::sReplicate(kHalfBox)), position, JPH::Quat::sIdentity(), JPH::EMotionType::Dynamic, JoltObjectLayers::kMoving);
            body.mAllowSleeping = false;
            body.mMotionQuality = i % kSide == 0 ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete;
            world.GetSystem().GetBodyInterface().CreateAndAddBody(body, JPH::EActivation::Activate);
        }
        StepMany(world, 1);
        for (int i = 0; i < kSceneSteps; ++i) {
            const uint64_t before = JoltRuntime::GetMemoryStats().allocatedBytes;
            StepMany(world, 1);
            ASSERT_LT(JoltRuntime::GetMemoryStats().allocatedBytes - before, kBytesPerStepBound) << "step " << i;
        }
    }

}  // namespace BECore::Tests
