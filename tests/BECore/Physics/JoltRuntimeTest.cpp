#include <Common/AllocCheck.h>
#include <Common/AssertBridge.h>
#include <Common/LogRecorder.h>
#include <Physics/Jolt/JoltRuntime.h>
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Core/Memory.h>
#include <Jolt/Core/IssueReporting.h>
#include <Jolt/Core/Array.h>
// clang-format on
#include <cstdint>
#include <cstring>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr size_t kBlockSize = 96;
        constexpr size_t kGrownSize = 4096;
        constexpr int kGrownElements = 1000;

        bool IsAligned(const void* pointer, size_t alignment) {
            return reinterpret_cast<uintptr_t>(pointer) % alignment == 0;
        }

    }  // namespace

    TEST(JoltRuntimeTest, AJoltContainerTakesItsBlocksFromTheEngineAndGivesThemBack) {
        const JoltMemoryStats before = JoltRuntime::GetMemoryStats();
        {
            JPH::Array<int> values;
            for (int i = 0; i < kGrownElements; ++i) {
                values.push_back(i);
            }
            const JoltMemoryStats alive = JoltRuntime::GetMemoryStats();
            EXPECT_GT(alive.liveBlocks, before.liveBlocks);
            EXPECT_GE(alive.allocatedBytes - before.allocatedBytes, kGrownElements * sizeof(int));
            EXPECT_EQ(values[kGrownElements - 1], kGrownElements - 1);
        }
        const JoltMemoryStats after = JoltRuntime::GetMemoryStats();
        EXPECT_EQ(after.liveBlocks, before.liveBlocks);
        EXPECT_GT(after.allocatedBlocks, before.allocatedBlocks);
    }

    TEST(JoltRuntimeTest, TheHooksGiveAlignedBlocksAndReallocateKeepsTheContent) {
        const JoltMemoryStats before = JoltRuntime::GetMemoryStats();

        for (const size_t alignment : {size_t{16}, size_t{32}, size_t{64}}) {
            void* const block = JPH::AlignedAllocate(kBlockSize, alignment);
            ASSERT_NE(block, nullptr);
            EXPECT_TRUE(IsAligned(block, alignment));
            JPH::AlignedFree(block);
        }

        void* block = JPH::Allocate(kBlockSize);
        ASSERT_NE(block, nullptr);
        EXPECT_TRUE(IsAligned(block, 16));
        std::memset(block, 0x5A, kBlockSize);
        block = JPH::Reallocate(block, kBlockSize, kGrownSize);
        ASSERT_NE(block, nullptr);
        for (size_t i = 0; i < kBlockSize; ++i) {
            ASSERT_EQ(static_cast<const uint8_t*>(block)[i], 0x5A) << "byte " << i;
        }
        // A smaller block keeps what still fits
        block = JPH::Reallocate(block, kGrownSize, kBlockSize / 2);
        ASSERT_NE(block, nullptr);
        EXPECT_EQ(static_cast<const uint8_t*>(block)[kBlockSize / 2 - 1], 0x5A);
        JPH::Free(block);

        // A null block is an allocation, and freeing nothing is not a free
        block = JPH::Reallocate(nullptr, 0, kBlockSize);
        ASSERT_NE(block, nullptr);
        JPH::Free(block);
        JPH::Free(nullptr);
        JPH::AlignedFree(nullptr);

        EXPECT_EQ(JoltRuntime::GetMemoryStats().liveBlocks, before.liveBlocks);
    }

    TEST(JoltRuntimeTest, TheAllocationProfilerNamesJoltsBlocks) {
        if constexpr (!AllocTracker::kEnabled) {
            GTEST_SKIP() << kNoAllocTracker;
        }
        const auto joltBlocks = [] {
            uint64_t count = 0;
            for (const AllocSiteStats& stats : AllocTracker::GetNameStats()) {
                count += (stats.name != nullptr && StringView(stats.name) == "jolt") ? stats.count : 0;
            }
            return count;
        };
        const uint64_t before = joltBlocks();
        JPH::Free(JPH::Allocate(kBlockSize));
        JPH::AlignedFree(JPH::AlignedAllocate(kBlockSize, 16));

        EXPECT_EQ(joltBlocks(), before + 2);
    }

    TEST(JoltRuntimeTest, JoltReportsItsMessagesAsWarningsOfTheEngineLog) {
        LogRecorder log;
        JPH::Trace("hello %d from %s\n", 42, "Jolt");
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Warning, {"[Jolt]", "hello 42 from Jolt"}), 1u);
        const LogRecorder::Entry* entry = log.Find(LogLevel::Warning, {"[Jolt]"});
        ASSERT_NE(entry, nullptr);
        EXPECT_NE(entry->message.back(), '\n');
    }

    TEST(JoltRuntimeTest, AJoltAssertionIsAnEngineAssertion) {
#ifndef JPH_ENABLE_ASSERTS
        GTEST_SKIP() << "Jolt has no assertions in this build";
#else
        int asserts = 0;
        String expression;
        String file;
        bool breakpoint = true;
        {
            AssertBridge::Capture capture([&](const AssertEvent& event) {
                ++asserts;
                expression = event.expression;
                file = event.file;
            });
            breakpoint = JPH::AssertFailed("a < b", nullptr, "Jolt/Fake.cpp", 7);
        }
        EXPECT_EQ(asserts, ENGINE_ENABLE_ASSERTS ? 1 : 0);
        EXPECT_EQ(breakpoint, !ENGINE_ENABLE_ASSERTS);
        if (ENGINE_ENABLE_ASSERTS) {
            EXPECT_EQ(expression, "a < b");
            EXPECT_EQ(file, "Jolt/Fake.cpp");
        }
#endif
    }

}  // namespace BECore::Tests
