#include <BECore/Clips/ClipTrack.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // Every duration and step here is a power of two, so the times add up exactly
        constexpr float kDuration = 1.0f;
        constexpr float kQuarter = 0.25f;
        constexpr float kHalf = 0.5f;

        struct Playback {
            uint32_t clip = 0;
            bool loop = true;
            float speed = 1.0f;
            float fade = 0.0f;
            bool restart = false;
        };

    }  // namespace

    TEST(ClipTrackTest, ALongStepOfALoopWrapsAndCountsItsPasses) {
        ClipHead head{.clip = 0};
        head.speed = 4.0f;

        const ClipStep step = head.Advance(1.0f + kQuarter / 4.0f, kDuration);

        EXPECT_EQ(step.from, 0.0f);
        EXPECT_EQ(step.to, kQuarter);
        EXPECT_EQ(step.wraps, 4.0);
        EXPECT_EQ(step.length, 4.25);
    }

    TEST(ClipTrackTest, AOneShotHoldsItsEndAndMovesNoMore) {
        ClipHead head{.clip = 0};
        head.loop = false;

        head.Advance(2.0f, kDuration);
        const ClipStep step = head.Advance(kHalf, kDuration);

        EXPECT_EQ(step.from, kDuration);
        EXPECT_EQ(step.to, kDuration);
        EXPECT_EQ(step.wraps, 0.0);
        EXPECT_TRUE(head.IsFinished(kDuration));
        EXPECT_FALSE(head.CanMove(kDuration));
    }

    TEST(ClipTrackTest, AnInterruptedFadeAsksForTheFreezeBeforeTheTrackChangesAndKeepsTheOutgoingHead) {
        ClipFadeTrack track;
        int freezes = 0;
        Optional<uint32_t> clipAtFreeze;
        float elapsedAtFreeze = 0.0f;
        const auto freeze = [&] {
            ++freezes;
            clipAtFreeze = track.current.clip;
            elapsedAtFreeze = track.fadeElapsed;
        };
        track.Play(Playback{.clip = 0}, freeze);
        track.Play(Playback{.clip = 1, .fade = 1.0f}, freeze);
        ASSERT_EQ(freezes, 0);
        track.AdvanceFade(kHalf);

        track.Play(Playback{.clip = 2, .fade = 1.0f}, freeze);

        EXPECT_EQ(freezes, 1);
        EXPECT_TRUE(clipAtFreeze == Optional<uint32_t>(1));
        EXPECT_EQ(elapsedAtFreeze, kHalf);
        EXPECT_TRUE(track.isFromFrozen);
        EXPECT_TRUE(track.outgoing.clip == Optional<uint32_t>(0));
        const ClipStep outgoing = track.AdvanceOutgoing(kQuarter, kDuration);
        EXPECT_EQ(outgoing.to, outgoing.from);
        EXPECT_EQ(track.outgoing.time, 0.0f);
    }

    TEST(ClipTrackTest, AStopRepeatedDuringAFadeOutDoesNotStartItOverAndAStopWithNoFadeCutsIt) {
        ClipFadeTrack track;
        const auto freeze = [] {};
        track.Play(Playback{.clip = 0}, freeze);
        track.Stop(1.0f, freeze);
        track.AdvanceFade(kHalf);

        track.Stop(1.0f, freeze);

        EXPECT_EQ(track.FadeProgress(), kHalf);
        track.Stop(0.0f, freeze);
        EXPECT_FALSE(track.IsFading());
    }

}  // namespace BECore::Tests
