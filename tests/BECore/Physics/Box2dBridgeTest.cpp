#include <BECore/Physics/BridgedWorld.h>
#include <Common/AllocCheck.h>
#include <Common/AssertBridge.h>
#include <Common/LogRecorder.h>
#include <Physics/Box2dRuntime.h>
#include <Physics/Box2dTaskBridge.h>
#include <TaskSystem/ThreadPool.h>
#include <box2d/box2d.h>
#include <cmath>
#include <cstdint>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kGroundHalfWidth = 10.0f;
        constexpr float kGroundHalfHeight = 1.0f;
        constexpr float kCircleRadius = 0.5f;
        constexpr float kDropHeight = 4.0f;
        constexpr float kRestSpeed = 0.01f;
        constexpr int kWorkers = 4;
        /// Long enough for the circle to fall from kDropHeight and settle
        constexpr int kSettleSteps = 240;
        constexpr int kStackedBoxes = 20;
        constexpr int kSteadySteps = 120;
        constexpr size_t kOwnThreadWorlds = 4;
        constexpr size_t kChurnCircles = 8;

        /// Box2D's own switch (base.h): upstream turns its assertions on in RelWithDebInfo too
#if !defined(NDEBUG) || defined(B2_ENABLE_ASSERT)
        constexpr bool kBox2dAsserts = true;
#else
        constexpr bool kBox2dAsserts = false;
#endif

        /// A static box whose top is at height zero
        void AddGround(b2WorldId world) {
            b2BodyDef definition = b2DefaultBodyDef();
            definition.position = {0.0f, -kGroundHalfHeight};
            const b2BodyId ground = b2CreateBody(world, &definition);
            const b2ShapeDef shape = b2DefaultShapeDef();
            const b2Polygon box = b2MakeBox(kGroundHalfWidth, kGroundHalfHeight);
            b2CreatePolygonShape(ground, &shape, &box);
        }

        b2BodyId AddCircle(b2WorldId world, float height) {
            b2BodyDef definition = b2DefaultBodyDef();
            definition.type = b2_dynamicBody;
            definition.position = {0.0f, height};
            const b2BodyId body = b2CreateBody(world, &definition);
            const b2ShapeDef shape = b2DefaultShapeDef();
            const b2Circle circle = {{0.0f, 0.0f}, kCircleRadius};
            b2CreateCircleShape(body, &shape, &circle);
            return body;
        }

        void AddStack(b2WorldId world, int count) {
            const b2ShapeDef shape = b2DefaultShapeDef();
            const b2Polygon box = b2MakeSquare(kCircleRadius);
            for (int i = 0; i < count; ++i) {
                b2BodyDef definition = b2DefaultBodyDef();
                definition.type = b2_dynamicBody;
                definition.position = {0.0f, kCircleRadius * static_cast<float>(2 * i + 1)};
                const b2BodyId body = b2CreateBody(world, &definition);
                b2CreatePolygonShape(body, &shape, &box);
            }
        }

        /// Replaces the oldest of a column of circles ahead of every step
        void ChurnCircles(BridgedWorld& world) {
            Array<b2BodyId, kChurnCircles> circles{};
            for (int step = 0; step < kSettleSteps; ++step) {
                const size_t slot = static_cast<size_t>(step) % kChurnCircles;
                if (B2_IS_NON_NULL(circles[slot])) {
                    b2DestroyBody(circles[slot]);
                }
                circles[slot] = AddCircle(world.Id(), kCircleRadius * static_cast<float>(2 * slot + 1));
                world.Step();
            }
        }

        /// Two workers, or the inline pool of a single-thread build
        UniquePtr<ThreadPool> MakeTestPool() {
#if BE_SINGLE_THREAD
            return MakeUnique<ThreadPool>(ThreadPool::InlineTag{});
#else
            return MakeUnique<ThreadPool>(2);
#endif
        }

        void Step(BridgedWorld& world, int steps) {
            for (int i = 0; i < steps; ++i) {
                world.Step();
            }
        }

    }  // namespace

    TEST(PhysicsWorldTest, AFallingCircleComesToRestOnAStaticBox) {
        const UniquePtr<ThreadPool> pool = MakeTestPool();
        BridgedWorld world(pool.get(), kWorkers);
        AddGround(world.Id());
        const b2BodyId circle = AddCircle(world.Id(), kDropHeight);

        Step(world, kSettleSteps);

        const b2Pos position = b2Body_GetPosition(circle);
        const b2Vec2 velocity = b2Body_GetLinearVelocity(circle);
        EXPECT_LT(position.y, kDropHeight);
        EXPECT_NEAR(position.y, kCircleRadius, B2_LINEAR_SLOP);
        EXPECT_NEAR(position.x, 0.0f, B2_LINEAR_SLOP);
        EXPECT_LT(std::hypot(velocity.x, velocity.y), kRestSpeed);
    }

    TEST(Box2dRuntimeTest, AWorldTakesItsBlocksFromTheEngineAndGivesThemAllBack) {
        const Box2dMemoryStats before = Box2dRuntime::GetMemoryStats();
        const int bytesBefore = b2GetByteCount();
        {
            BridgedWorld world(nullptr, 1);
            AddGround(world.Id());
            AddStack(world.Id(), kStackedBoxes);
            world.Step();

            const Box2dMemoryStats alive = Box2dRuntime::GetMemoryStats();
            EXPECT_GT(alive.liveBlocks, before.liveBlocks);
            EXPECT_GT(alive.liveBytes, before.liveBytes);
            EXPECT_GT(b2GetByteCount(), bytesBefore);
        }
        const Box2dMemoryStats after = Box2dRuntime::GetMemoryStats();
        EXPECT_EQ(after.liveBlocks, before.liveBlocks);
        EXPECT_EQ(after.liveBytes, before.liveBytes);
        EXPECT_EQ(b2GetByteCount(), bytesBefore);
    }

    TEST(Box2dRuntimeTest, AStepOfARestingWorldAllocatesNothing) {
        const UniquePtr<ThreadPool> pool = MakeTestPool();
        // Without sleep, so the solver and its tasks run in every measured step
        BridgedWorld world(pool.get(), kWorkers, false);
        AddGround(world.Id());
        AddStack(world.Id(), kStackedBoxes);
        Step(world, kSettleSteps);

        const uint64_t blocks = Box2dRuntime::GetMemoryStats().allocatedBlocks;
        const uint64_t tasks = world.GetEnqueuedTaskCount();
        ExpectNoAllocations([&] { Step(world, kSteadySteps); });

        EXPECT_EQ(Box2dRuntime::GetMemoryStats().allocatedBlocks, blocks);
#if !BE_SINGLE_THREAD
        EXPECT_GT(world.GetEnqueuedTaskCount(), tasks);
#endif
    }

    TEST(Box2dRuntimeTest, TheBlocksAreKeptOnlyWhileAWorldLives) {
        // No case leaves a world behind
        ASSERT_EQ(Box2dRuntime::GetMemoryStats().liveBlocks, 0u);
        {
            BridgedWorld world(nullptr, 1);
            AddGround(world.Id());
            AddStack(world.Id(), kStackedBoxes);
            world.Step();

            // The arrays that grew on the way gave their first blocks back
            const Box2dMemoryStats alive = Box2dRuntime::GetMemoryStats();
            EXPECT_GT(alive.cachedBlocks, 0u);
            EXPECT_GT(alive.cachedBytes, 0u);
        }
        const Box2dMemoryStats after = Box2dRuntime::GetMemoryStats();
        EXPECT_EQ(after.liveBlocks, 0u);
        EXPECT_EQ(after.cachedBlocks, 0u);
        EXPECT_EQ(after.cachedBytes, 0u);
    }

    TEST(Box2dRuntimeTest, WorldsChurningOnThreadsOfTheirOwnGiveEveryBlockBack) {
        if (!Thread::kAvailable) {
            GTEST_SKIP() << "a single-thread build has no thread to step a world on";
        }
        const Box2dMemoryStats before = Box2dRuntime::GetMemoryStats();
        {
            // Worlds are made and destroyed on one thread (Box2D keeps them in an unlocked array)
            Array<UniquePtr<BridgedWorld>, kOwnThreadWorlds> worlds;
            for (UniquePtr<BridgedWorld>& world : worlds) {
                world = MakeUnique<BridgedWorld>(nullptr, 1);
                AddGround(world->Id());
            }
            Array<Thread, kOwnThreadWorlds> threads;
            for (size_t i = 0; i < kOwnThreadWorlds; ++i) {
                threads[i] = Thread("Box2d churn", [world = worlds[i].get()] { ChurnCircles(*world); });
            }
            for (Thread& thread : threads) {
                thread.join();
            }
        }
        const Box2dMemoryStats after = Box2dRuntime::GetMemoryStats();
        EXPECT_EQ(after.liveBlocks, before.liveBlocks);
        EXPECT_EQ(after.liveBytes, before.liveBytes);
    }

    TEST(Box2dRuntimeTest, Box2dReportsToTheEngineLogAndAssert) {
        if (kBox2dAsserts && !ENGINE_ENABLE_ASSERTS) {
            GTEST_SKIP() << "Box2D traps on a refused input where it has assertions and the engine's are off";
        }
        LogRecorder log;
        int asserts = 0;
        {
            AssertBridge::Capture capture([&](const AssertEvent&) { ++asserts; });
            b2SetLengthUnitsPerMeter(-1.0f);  // an input Box2D refuses: it logs, asserts and changes nothing
        }
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Warning, {"[Box2D]", "invalid input"}), 1u);
        // Returning from here at all shows that the hook told Box2D not to trap
        EXPECT_EQ(asserts, kBox2dAsserts ? 1 : 0);
    }

    TEST(Box2dTaskBridgeTest, AWorldWithoutWorkersToForkToIsSerialAndHasNoCallbacks) {
        ThreadPool inlinePool(ThreadPool::InlineTag{});
        const auto expectSerial = [](ThreadPool* pool, int workerCount) {
            Box2dTaskBridge bridge(pool);
            b2WorldDef definition = b2DefaultWorldDef();
            bridge.ApplyTo(definition, workerCount);
            // More than one worker with no callbacks would make Box2D start threads of its own
            EXPECT_EQ(definition.workerCount, 1);
            EXPECT_EQ(definition.enqueueTask, nullptr);
            EXPECT_EQ(definition.finishTask, nullptr);
        };
        expectSerial(nullptr, kWorkers);
        expectSerial(&inlinePool, kWorkers);
#if !BE_SINGLE_THREAD
        ThreadPool pool(1);
        expectSerial(&pool, 1);
        expectSerial(&pool, 0);

        Box2dTaskBridge bridge(&pool);
        b2WorldDef definition = b2DefaultWorldDef();
        bridge.ApplyTo(definition, B2_MAX_WORKERS + 1);
        EXPECT_EQ(definition.workerCount, B2_MAX_WORKERS);
        EXPECT_NE(definition.enqueueTask, nullptr);
        EXPECT_NE(definition.finishTask, nullptr);
#endif
    }

}  // namespace BECore::Tests
