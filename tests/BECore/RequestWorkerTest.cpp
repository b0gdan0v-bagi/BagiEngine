#include <BECore/Utils/RequestWorker.h>
#include <Common/Printers.h>
#include <Common/SharedPtr.h>
#include <Common/Wait.h>
#include <gtest/gtest.h>

// Every gate of an ask here opens on the cancel flag too, so a case that fails early still destroys its worker at once

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kThreadOrder = 250;

        using IntWorker = RequestWorker<int, int>;

        /// The next reply, waited for
        Optional<int> NextReply(IntWorker& worker) {
            Optional<int> reply;
            WaitUntil([&] {
                reply = worker.TakeReply();
                return reply.has_value();
            });
            return reply;
        }

    }  // namespace

    TEST(RequestWorkerTest, AStartWaitsForTheRunningRequestAndReplacesTheWaitingOne) {
        std::atomic<int> entered{0};
        std::atomic<bool> release{false};
        std::atomic<bool> cancelled{false};
        Vector<int> asked;  // the worker's until the last reply is taken
        IntWorker worker(BE_LOCK_SITE("Test worker"), "Test worker", kThreadOrder, [&](const int& request, const std::atomic<bool>& cancel) {
            asked.push_back(request);
            ++entered;
            if (request == 1) {
                WaitUntil([&] { return release.load() || cancel.load(); });
                cancelled = cancel.load();
            }
            return request;
        });
        worker.Start(1);
        ASSERT_TRUE(WaitUntil([&] { return entered.load() == 1; }));
        worker.Start(2);
        worker.Start(3);
        release = true;

        // The answer of the first may be replaced by the next before it is read
        ASSERT_TRUE(WaitUntil([&] { return worker.TakeReply() == Optional<int>(3); }));
        EXPECT_EQ(asked, (Vector<int>{1, 3}));
        EXPECT_FALSE(cancelled.load());
    }

    TEST(RequestWorkerTest, AReplaceGivesUpWhatCameBeforeAndOnlyTheNewestIsAnswered) {
        std::atomic<int> entered{0};
        std::atomic<int> answered{0};
        std::atomic<int> aborts{0};
        std::atomic<bool> release{false};
        IntWorker worker(
            BE_LOCK_SITE("Test worker"), "Test worker", kThreadOrder,
            [&](const int& request, const std::atomic<bool>& cancel) {
                ++entered;
                if (request != 0) {
                    WaitUntil([&] { return (request == 2 && release.load()) || cancel.load(); });
                }
                return request;
            },
            [&answered] { ++answered; }, [&aborts] { ++aborts; });
        worker.Replace(0);
        ASSERT_TRUE(WaitUntil([&] { return answered.load() == 1; }));

        worker.Replace(1);
        ASSERT_TRUE(WaitUntil([&] { return entered.load() == 2; }));
        EXPECT_FALSE(worker.TakeReply().has_value()) << "the reply not taken before this request";
        EXPECT_EQ(aborts.load(), 0) << "nothing was under way";

        worker.Replace(2);
        ASSERT_TRUE(WaitUntil([&] { return entered.load() == 3; }));
        EXPECT_EQ(aborts.load(), 1);
        EXPECT_FALSE(worker.TakeReply().has_value()) << "the reply of the request given up";

        release = true;
        EXPECT_EQ(NextReply(worker), Optional<int>(2));
    }

    TEST(RequestWorkerTest, ACancelDropsTheWaitingRequestAndTheRunningOneStillAnswers) {
        std::atomic<int> entered{0};
        Vector<int> asked;  // the worker's until the last reply is taken
        IntWorker worker(BE_LOCK_SITE("Test worker"), "Test worker", kThreadOrder, [&](const int& request, const std::atomic<bool>& cancel) {
            asked.push_back(request);
            ++entered;
            if (request == 1) {
                WaitUntil([&] { return cancel.load(); });
            }
            return cancel.load() ? -request : request;
        });
        worker.Start(1);
        ASSERT_TRUE(WaitUntil([&] { return entered.load() == 1; }));
        worker.Start(2);
        worker.Cancel();
        EXPECT_EQ(NextReply(worker), Optional<int>(-1));

        worker.Cancel();  // with nothing under way it cancels nothing that follows
        worker.Start(3);
        EXPECT_EQ(NextReply(worker), Optional<int>(3));
        EXPECT_EQ(asked, (Vector<int>{1, 3}));
    }

    TEST(RequestWorkerTest, DestructionAbortsAgainUntilTheAskReturns) {
        std::atomic<bool> entered{false};
        std::atomic<bool> aborted{false};
        std::atomic<int> aborts{0};
        {
            // Blocked as a call that reads no flag, and whose first abort comes too early to stop it
            IntWorker worker(
                BE_LOCK_SITE("Test worker"), "Test worker", kThreadOrder,
                [&](const int& request, const std::atomic<bool>&) {
                    entered = true;
                    aborted = WaitUntil([&aborts] { return aborts.load() >= 2; });
                    return request;
                },
                {}, [&aborts] { ++aborts; });
            worker.Start(1);
            ASSERT_TRUE(WaitUntil([&] { return entered.load(); }));
        }
        EXPECT_TRUE(aborted.load()) << "the ask returned by the wait limit, not by an abort";
    }

    TEST(RequestWorkerTest, TheReplyHookFindsTheReplyInPlaceAndTheRequestGone) {
        using Request = SharedPtr<int>;
        RequestWorker<Request, int>* owner = nullptr;
        Request watched;
        Optional<int> seen;
        bool requestGone = false;
        std::atomic<bool> woken{false};
        RequestWorker<Request, int> worker(
            BE_LOCK_SITE("Test worker"), "Test worker", kThreadOrder, [](const Request& request, const std::atomic<bool>&) { return *request; },
            [&] {
                requestGone = watched.use_count() == 1;
                seen = owner->TakeReply();
                woken = true;
            });
        owner = &worker;
        Request request = MakeShared<int>(7);
        watched = request;
        worker.Start(std::move(request));

        ASSERT_TRUE(WaitUntil([&] { return woken.load(); }));
        EXPECT_EQ(seen, Optional<int>(7));
        EXPECT_TRUE(requestGone);
    }

}  // namespace BECore::Tests
