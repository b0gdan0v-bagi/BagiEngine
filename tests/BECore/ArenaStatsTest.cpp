#include <BECore/Memory/ArenaStats.h>
#include <BECore/Profiler/Alloc/AllocTracker.h>
#include <Common/AllocCheck.h>
#include <Common/Wait.h>
#include <atomic>
#include <cstring>
#include <gtest/gtest.h>
#include <thread>
#include <type_traits>
#include <utility>

namespace BECore::Tests {

    namespace {

        /// The entry called @p name; `found` is false when the registry has none
        struct Found {
            bool found = false;
            ArenaStatsEntry entry;
        };

        Found Find(const char* name) {
            for (const ArenaStatsEntry& entry : GetArenaStats()) {
                if (std::strcmp(entry.name, name) == 0) {
                    return {true, entry};
                }
            }
            return {};
        }

        /// Claims every free slot and returns the handles, so a test can see the table full
        Vector<ArenaStatsSlot> ClaimAll() {
            Vector<ArenaStatsSlot> slots;
            for (uint32_t i = 0; i < ArenaStats::kMaxArenas; ++i) {
                ArenaStatsSlot slot = ArenaStatsSlot::Claim("FillerArena");
                if (!slot.IsValid()) {
                    break;
                }
                slots.push_back(std::move(slot));
            }
            return slots;
        }

    }  // namespace

    TEST(ArenaStatsTest, ASnapshotHoldsWhatTheOwnerPublished) {
        ArenaStatsSlot slot = ArenaStatsSlot::Claim("PublishedArena");
        ASSERT_TRUE(slot.IsValid());
        slot.PublishCapacity(4096, 2);
        slot.PublishUsed(300);
        slot.PublishUsed(100);
        slot.CountOverflow();
        slot.CountOverflow();
        slot.CountReset();

        const Found found = Find("PublishedArena");
        slot.Release();
        ASSERT_TRUE(found.found);
        EXPECT_EQ(found.entry.capacity, 4096u);
        EXPECT_EQ(found.entry.chunks, 2u);
        EXPECT_EQ(found.entry.used, 100u);
        EXPECT_EQ(found.entry.peak, 300u);
        EXPECT_EQ(found.entry.overflows, 2u);
        EXPECT_EQ(found.entry.resets, 1u);
    }

    TEST(ArenaStatsTest, AReleasedSlotLeavesTheSnapshotAndIsReusedClean) {
        const uint32_t before = ArenaStats::GetLiveCount();
        ArenaStatsSlot first = ArenaStatsSlot::Claim("FirstUse");
        first.PublishUsed(777);
        first.CountOverflow();
        EXPECT_EQ(ArenaStats::GetLiveCount(), before + 1);
        first.Release();
        EXPECT_FALSE(first.IsValid());
        EXPECT_FALSE(Find("FirstUse").found);
        EXPECT_EQ(ArenaStats::GetLiveCount(), before);

        ArenaStatsSlot second = ArenaStatsSlot::Claim("SecondUse");
        const Found found = Find("SecondUse");
        second.Release();
        ASSERT_TRUE(found.found);
        EXPECT_EQ(found.entry.used, 0u);
        EXPECT_EQ(found.entry.peak, 0u);
        EXPECT_EQ(found.entry.overflows, 0u);
    }

    // A copy released twice would free the slot another arena has claimed meanwhile
    static_assert(!std::is_copy_constructible_v<ArenaStatsSlot> && !std::is_copy_assignable_v<ArenaStatsSlot>);

    TEST(ArenaStatsTest, AMoveTakesTheSlotAndLeavesNothingToRelease) {
        const uint32_t before = ArenaStats::GetLiveCount();
        ArenaStatsSlot source = ArenaStatsSlot::Claim("MovedArena");
        ArenaStatsSlot target = std::move(source);
        EXPECT_FALSE(source.IsValid());
        EXPECT_TRUE(target.IsValid());
        EXPECT_EQ(ArenaStats::GetLiveCount(), before + 1);

        source.Release();
        EXPECT_TRUE(Find("MovedArena").found);
        target.Release();
        EXPECT_EQ(ArenaStats::GetLiveCount(), before);
    }

    TEST(ArenaStatsTest, AMoveAssignmentReleasesTheSlotHeldBefore) {
        const uint32_t before = ArenaStats::GetLiveCount();
        ArenaStatsSlot held = ArenaStatsSlot::Claim("ReplacedArena");
        ArenaStatsSlot next = ArenaStatsSlot::Claim("ReplacingArena");
        held = std::move(next);
        EXPECT_EQ(ArenaStats::GetLiveCount(), before + 1);
        EXPECT_FALSE(Find("ReplacedArena").found);
        EXPECT_TRUE(Find("ReplacingArena").found);
        EXPECT_FALSE(next.IsValid());
        held.Release();
        EXPECT_EQ(ArenaStats::GetLiveCount(), before);
    }

    TEST(ArenaStatsTest, AFullTableAnswersNoneAndTheNoneHandleIsInert) {
        Vector<ArenaStatsSlot> slots = ClaimAll();
        const ArenaStatsSlot none = ArenaStatsSlot::Claim("OneTooMany");
        EXPECT_FALSE(none.IsValid());

        ArenaStatsSlot inert;
        inert.PublishCapacity(1, 1);
        inert.PublishUsed(1);
        inert.CountOverflow();
        inert.CountReset();
        inert.Release();
        EXPECT_FALSE(Find("OneTooMany").found);

        ASSERT_FALSE(slots.empty());
        slots.back().Release();
        ArenaStatsSlot again = ArenaStatsSlot::Claim("FitsAgain");
        EXPECT_TRUE(again.IsValid());
        again.Release();
        slots.pop_back();
        for (ArenaStatsSlot& slot : slots) {
            slot.Release();
        }
    }

    TEST(ArenaStatsTest, TotalsSumTheArenasAlive) {
        const ArenaTotals before = GetArenaTotals();
        ArenaStatsSlot a = ArenaStatsSlot::Claim("TotalsA");
        ArenaStatsSlot b = ArenaStatsSlot::Claim("TotalsB");
        a.PublishCapacity(1000, 1);
        a.PublishUsed(40);
        a.CountOverflow();
        b.PublishCapacity(2000, 1);
        b.PublishUsed(60);
        b.PublishUsed(10);
        b.CountOverflow();
        b.CountOverflow();

        const ArenaTotals totals = GetArenaTotals();
        a.Release();
        b.Release();
        EXPECT_EQ(totals.capacity - before.capacity, 3000u);
        EXPECT_EQ(totals.used - before.used, 50u);
        EXPECT_EQ(totals.peak - before.peak, 100u);
        EXPECT_EQ(totals.overflows - before.overflows, 3u);

        const ArenaTotals after = GetArenaTotals();
        EXPECT_EQ(after.capacity, before.capacity);
        EXPECT_EQ(after.used, before.used);
    }

    TEST(ArenaStatsTest, AThreadThatClaimsAndEndsLeavesNoEntry) {
        const uint32_t before = ArenaStats::GetLiveCount();
        std::atomic<bool> counted{false};
        std::thread thread([&] {
            ArenaStatsSlot slot = ArenaStatsSlot::Claim("ThreadArena");
            slot.PublishUsed(5);
            counted.store(Find("ThreadArena").found, std::memory_order_relaxed);
            slot.Release();
        });
        thread.join();
        EXPECT_TRUE(counted.load(std::memory_order_relaxed));
        EXPECT_FALSE(Find("ThreadArena").found);
        EXPECT_EQ(ArenaStats::GetLiveCount(), before);
    }

    TEST(ArenaStatsTest, ConcurrentClaimsGetDistinctSlots) {
        constexpr uint32_t kThreads = 8;
        const uint32_t before = ArenaStats::GetLiveCount();
        std::atomic<uint32_t> claimed{0};
        std::atomic<bool> release{false};
        std::atomic<uint32_t> valid{0};

        Vector<std::thread> threads;
        for (uint32_t i = 0; i < kThreads; ++i) {
            threads.emplace_back([&, i] {
                ArenaStatsSlot slot = ArenaStatsSlot::Claim("ConcurrentArena");
                slot.PublishUsed(i + 1);
                if (slot.IsValid()) {
                    valid.fetch_add(1, std::memory_order_relaxed);
                }
                claimed.fetch_add(1, std::memory_order_release);
                WaitUntil([&] { return release.load(std::memory_order_acquire); });
                slot.Release();
            });
        }
        const bool allClaimed = WaitUntil([&] { return claimed.load(std::memory_order_acquire) == kThreads; });

        uint32_t sumOfUsed = 0;
        uint32_t entries = 0;
        for (const ArenaStatsEntry& entry : GetArenaStats()) {
            if (std::strcmp(entry.name, "ConcurrentArena") == 0) {
                ++entries;
                sumOfUsed += static_cast<uint32_t>(entry.used);
            }
        }
        const uint32_t live = ArenaStats::GetLiveCount();

        release.store(true, std::memory_order_release);
        for (std::thread& thread : threads) {
            thread.join();
        }
        ASSERT_TRUE(allClaimed);
        EXPECT_EQ(valid.load(), kThreads);
        EXPECT_EQ(live, before + kThreads);
        EXPECT_EQ(entries, kThreads);
        // Each thread published its own number into its own slot: two threads on one slot would lose one
        EXPECT_EQ(sumOfUsed, kThreads * (kThreads + 1) / 2);
        EXPECT_EQ(ArenaStats::GetLiveCount(), before);
    }

    TEST(ArenaStatsTest, TheAllocTrackerForwardsTheRegistrysSnapshot) {
        constexpr uint64_t kUsed = 77;
        ArenaStatsSlot slot = ArenaStatsSlot::Claim("ForwardedArena");
        ASSERT_TRUE(slot.IsValid());
        slot.PublishUsed(kUsed);

        const Vector<ArenaStatsEntry> direct = GetArenaStats();
        const Vector<ArenaStatsEntry> forwarded = AllocTracker::GetArenaStats();
        ASSERT_EQ(forwarded.size(), direct.size());
        for (size_t i = 0; i < direct.size(); ++i) {
            EXPECT_STREQ(forwarded[i].name, direct[i].name);
            EXPECT_EQ(forwarded[i].used, direct[i].used);
        }
        const Found mine = Find("ForwardedArena");
        ASSERT_TRUE(mine.found);
        EXPECT_EQ(mine.entry.used, kUsed);
        slot.Release();
    }

    TEST(ArenaStatsTest, ARefillReplacesWhatTheListHeld) {
        ArenaStatsSlot kept = ArenaStatsSlot::Claim("KeptArena");
        ArenaStatsSlot gone = ArenaStatsSlot::Claim("GoneArena");
        Vector<ArenaStatsEntry> entries;
        GetArenaStatsInto(entries);
        gone.Release();

        GetArenaStatsInto(entries);
        kept.Release();

        size_t keptRows = 0;
        for (const ArenaStatsEntry& entry : entries) {
            keptRows += std::strcmp(entry.name, "KeptArena") == 0 ? 1 : 0;
            EXPECT_STRNE(entry.name, "GoneArena");
        }
        EXPECT_EQ(keptRows, 1u);
    }

    TEST(ArenaStatsTest, ARefillOfAFilledListAllocatesNothing) {
        ArenaStatsSlot slot = ArenaStatsSlot::Claim("SteadyArena");
        Vector<ArenaStatsEntry> entries;
        GetArenaStatsInto(entries);
        ExpectNoAllocations([&entries] { GetArenaStatsInto(entries); });
        slot.Release();
    }

}  // namespace BECore::Tests
