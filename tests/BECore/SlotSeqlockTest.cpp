#include <BECore/Memory/SlotSeqlock.h>
#include <cstdint>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// Plain fields: one thread plays both the owner and the reader, so the interleaving is the test's to choose
        struct Payload {
            uint64_t first = 0;
            uint64_t second = 0;
        };

        void ClaimAndPublish(SlotSeqlock& seqlock, Payload& slot, uint64_t owner) {
            EXPECT_TRUE(seqlock.TryClaim());
            slot = {owner, owner};
            seqlock.Publish();
        }

    }  // namespace

    TEST(SlotSeqlockTest, ASlotNobodyTouchesIsRead) {
        SlotSeqlock seqlock;
        Payload slot;
        ClaimAndPublish(seqlock, slot, 1);

        Payload copied;
        EXPECT_TRUE(seqlock.TryRead([&] { copied = slot; }));
        EXPECT_EQ(copied.first, 1u);
        EXPECT_EQ(copied.second, 1u);
    }

    TEST(SlotSeqlockTest, ASlotReclaimedBetweenTheReadersChecksIsNotTakenHalfWritten) {
        SlotSeqlock seqlock;
        Payload slot;
        ClaimAndPublish(seqlock, slot, 1);

        Payload copied;
        const bool taken = seqlock.TryRead(
            [&] {
                copied = slot;
                slot.second = 2;
                seqlock.Publish();
            },
            [&] {
                seqlock.Release();
                EXPECT_TRUE(seqlock.TryClaim());
                slot.first = 2;
            });
        EXPECT_FALSE(taken) << "copied " << copied.first << " and " << copied.second;
    }

    TEST(SlotSeqlockTest, ASlotThatChangesHandsDuringTheCopyIsDropped) {
        SlotSeqlock seqlock;
        Payload slot;
        ClaimAndPublish(seqlock, slot, 1);

        EXPECT_FALSE(seqlock.TryRead([&] {
            seqlock.Release();
            ClaimAndPublish(seqlock, slot, 2);
        }));
    }

}  // namespace BECore::Tests
