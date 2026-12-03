#include <BECore/Logger/LogEvent.h>
#include <BECore/RoomStore/ScriptedRoomStore.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/Wait.h>
#include <RoomServer/DemoCardGame.h>
#include <RoomStore/RoomStoreWorker.h>
#include <atomic>
#include <gtest/gtest.h>
#include <thread>

namespace BECore::Tests {

    namespace {

        using namespace std::chrono_literals;

        constexpr StringView kAccount = "00112233445566778899aabbccddeeff";
        /// A wait before another try that no test sits out: only Stop() ends it
        constexpr std::chrono::milliseconds kNever = std::chrono::hours(1);

        /// Retries that come at once and never run out
        RoomStoreWorkerSettings QuickRetries() {
            RoomStoreWorkerSettings settings;
            settings.retryDelay = 1ms;
            settings.maxRetryDelay = 2ms;
            settings.maxApplyTries = 1'000'000;
            return settings;
        }

        RoomStoreWorkerSettings NoRetryInTime() {
            RoomStoreWorkerSettings settings;
            settings.retryDelay = kNever;
            settings.maxRetryDelay = kNever;
            return settings;
        }

        class RoomStoreWorkerTest : public ::testing::Test {
        protected:
            void SetUp() override {
                ASSERT_TRUE(registry.Register(SeatedGameInfo{"cards", DemoCardGame::kSeatCount}, [] { return MakeUnique<DemoCardGame>(); }, &ApplyDemoCardRecords));
                ASSERT_TRUE(
                    registry.Register(SeatedGameInfo{"refusing", DemoCardGame::kSeatCount}, [] { return MakeUnique<DemoCardGame>(); }, [](const SeatedMatch&, Span<SeatedRecord>) { return false; }));
            }

            void TearDown() override {
                store.Release();
                worker.reset();
            }

            void Start(RoomStoreWorkerSettings settings = QuickRetries()) {
                worker = MakeUnique<RoomStoreWorker>(store, registry, settings, [this] { ++wakes; });
            }

            /// A finished match of one account; returns the request's id
            uint64_t Apply(StringView matchId, StringView game = "cards") {
                RoomRecordRequest request = MakeRequest(RoomRecordOp::Apply, game);
                request.match.id = String(matchId);
                request.match.finished = true;
                request.match.seats.push_back(SeatedMatchSeat{true, String(kAccount), SeatedSeatEnd::Present});
                return Submit(std::move(request));
            }

            uint64_t Read() {
                RoomRecordRequest request = MakeRequest(RoomRecordOp::Read, "cards");
                request.account = String(kAccount);
                return Submit(std::move(request));
            }

            uint64_t Delete() {
                RoomRecordRequest request = MakeRequest(RoomRecordOp::Delete, "");
                request.account = String(kAccount);
                return Submit(std::move(request));
            }

            /// Adds what the worker has ready to `results`
            void Drain() {
                worker->Drain(scratch);
                for (RoomRecordResult& result : scratch) {
                    results.push_back(std::move(result));
                }
            }

            [[nodiscard]] bool WaitForResults(size_t count) {
                return WaitUntil([&] {
                    Drain();
                    return results.size() >= count;
                });
            }

            [[nodiscard]] bool WaitForCalls(StringView stem, size_t count) {
                return WaitUntil([&] { return store.Count(stem) >= count; });
            }

            /// "1+ 2-": the ids of `results` in the order they came, with whether each succeeded
            [[nodiscard]] String Outcomes() const {
                String text;
                for (const RoomRecordResult& result : results) {
                    text += Format("{}{}{}", text.empty() ? "" : " ", result.id, result.ok ? "+" : "-");
                }
                return text;
            }

            SeatedGameRegistry registry;
            ScriptedRoomStore store;
            std::atomic<int> wakes{0};
            UniquePtr<RoomStoreWorker> worker;
            Vector<RoomRecordResult> results;
            Vector<RoomRecordResult> scratch;

        private:
            RoomRecordRequest MakeRequest(RoomRecordOp op, StringView game) {
                RoomRecordRequest request;
                request.op = op;
                request.game = String(game);
                return request;
            }

            uint64_t Submit(RoomRecordRequest request) {
                request.id = ++_requests;
                worker->Submit(std::move(request));
                return _requests;
            }

            uint64_t _requests = 0;
        };

    }  // namespace

    TEST_F(RoomStoreWorkerTest, AMatchTheStorageFailedIsTriedAgainBeforeTheNextOneAndStoredOnce) {
        store.FailApplies(3);
        Start();
        Apply("first");
        Apply("second");
        ASSERT_TRUE(WaitForResults(2));
        EXPECT_EQ(Outcomes(), "1+ 2+");
        EXPECT_EQ(store.Calls(), (Vector<String>{"open", "apply first", "apply first", "apply first", "apply first", "apply second"}));
        ASSERT_EQ(results[1].records.size(), 1u);
        EXPECT_EQ(results[1].records[0].record.number, Optional<int64_t>(2));
        EXPECT_GT(wakes.load(), 0);
    }

    TEST_F(RoomStoreWorkerTest, WhileAMatchWaitsForItsNextTryReadsAndDeletionsFailWithoutBeingRun) {
        store.SetDown(true);
        store.HoldApplies();
        Start();
        Apply("unsaved");
        Read();  // behind the match before it has failed
        ASSERT_TRUE(WaitForCalls("apply", 1));
        Drain();
        EXPECT_TRUE(results.empty());

        store.Release();
        ASSERT_TRUE(WaitForResults(1));
        Read();
        Delete();
        // Refused inside Submit(), so they are there at once
        Drain();
        EXPECT_EQ(Outcomes(), "2- 3- 4-");
        EXPECT_EQ(store.Count("read"), 0u);
        EXPECT_EQ(store.Count("delete"), 0u);

        store.SetDown(false);
        ASSERT_TRUE(WaitForResults(4));
        Read();
        ASSERT_TRUE(WaitForResults(5));
        EXPECT_EQ(Outcomes(), "2- 3- 4- 1+ 5+");
        EXPECT_EQ(results[4].records[0].record.number, Optional<int64_t>(1));
    }

    TEST_F(RoomStoreWorkerTest, SubmitDoesNotWaitForASlowStore) {
        store.HoldApplies();
        Start();
        Apply("slow");
        ASSERT_TRUE(WaitForCalls("apply", 1));
        constexpr int kReads = 50;
        for (int i = 0; i < kReads; ++i) {
            Read();
        }
        Drain();
        EXPECT_TRUE(results.empty()) << "a store that is only slow fails nothing";
        store.Release();
        ASSERT_TRUE(WaitForResults(kReads + 1));
        for (const RoomRecordResult& result : results) {
            EXPECT_TRUE(result.ok) << result.id;
        }
    }

    TEST_F(RoomStoreWorkerTest, WhatIsOverACapIsAnsweredAsFailedAndTheRestIsDone) {
        LogRecorder log;
        store.HoldApplies();
        RoomStoreWorkerSettings settings = QuickRetries();
        settings.maxWaitingApplies = 2;
        settings.maxWaitingLookups = 2;
        Start(settings);
        Apply("running");
        ASSERT_TRUE(WaitForCalls("apply", 1));
        Apply("waiting");
        Apply("one too many");
        Read();
        Read();
        Delete();
        Drain();
        EXPECT_EQ(Outcomes(), "3- 6-");
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"a match is dropped"}), 1u);

        store.Release();
        ASSERT_TRUE(WaitForResults(6));
        EXPECT_EQ(Outcomes(), "3- 6- 1+ 2+ 4+ 5+");
        EXPECT_EQ(store.Count("apply one too many"), 0u);
    }

    TEST_F(RoomStoreWorkerTest, AMatchTheRuleRefusesIsDroppedAtOnce) {
        LogRecorder log;
        Start(NoRetryInTime());
        Apply("refused", "refusing");
        Apply("taken");
        ASSERT_TRUE(WaitForResults(2));
        EXPECT_EQ(Outcomes(), "1- 2+");
        EXPECT_EQ(store.Count("apply refused"), 1u);
        LogEvent::Flush();
        EXPECT_NE(log.Find(LogLevel::Error, {"a match is dropped", "record_rule_failed"}), nullptr);
    }

    TEST_F(RoomStoreWorkerTest, AMatchIsDroppedAfterItsLastTryAndNoLineNamesTheAccount) {
        LogRecorder log;
        store.SetDown(true);
        RoomStoreWorkerSettings settings = QuickRetries();
        settings.maxApplyTries = 3;
        Start(settings);
        Apply("hopeless");
        ASSERT_TRUE(WaitForResults(1));
        EXPECT_EQ(Outcomes(), "1-");
        EXPECT_EQ(store.Count("apply"), 3u);

        // The match is gone, so a read is run again, and fails on its own
        Read();
        ASSERT_TRUE(WaitForResults(2));
        EXPECT_EQ(store.Count("read"), 1u);
        store.SetDown(false);
        Read();
        ASSERT_TRUE(WaitForResults(3));
        EXPECT_EQ(Outcomes(), "1- 2- 3+");

        LogEvent::Flush();
        EXPECT_NE(log.Find(LogLevel::Error, {"a match is dropped after 3 tries"}), nullptr);
        // One line when the storage starts to fail, whatever the number of failed calls, and one when it is back
        EXPECT_EQ(log.Count(LogLevel::Warning, {"the storage failed"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Info, {"the storage answers again"}), 1u);
        for (const LogLevel level : {LogLevel::Debug, LogLevel::Info, LogLevel::Warning, LogLevel::Error}) {
            EXPECT_EQ(log.Count(level, {kAccount}), 0u);
        }
    }

    TEST_F(RoomStoreWorkerTest, StopTriesAWaitingMatchAtOnceAndWritesWhatIsBehindIt) {
        store.FailApplies(1);
        store.HoldApplies();
        Start(NoRetryInTime());
        Apply("failed once");
        Apply("behind it");
        store.Release();
        ASSERT_TRUE(WaitForCalls("apply", 1));
        worker->Stop();
        Drain();
        EXPECT_EQ(Outcomes(), "1+ 2+");
    }

    TEST_F(RoomStoreWorkerTest, StopFailsWaitingReadsAtOnceAndMakesWaitingDeletions) {
        store.HoldApplies();
        Start();
        Apply("running");
        ASSERT_TRUE(WaitForCalls("apply", 1));
        Delete();
        Read();
        std::thread stopper([this] { worker->Stop(); });
        // The read is answered while the running call still holds the thread
        EXPECT_TRUE(WaitForResults(1));
        store.Release();
        stopper.join();
        Drain();
        EXPECT_EQ(Outcomes(), "3- 1+ 2+");
        EXPECT_EQ(store.Count("read"), 0u);

        Apply("too late");
        Drain();
        EXPECT_EQ(Outcomes(), "3- 1+ 2+ 4-");
    }

    TEST_F(RoomStoreWorkerTest, StopGivesUpOnAStoreThatKeepsFailingAndSaysHowMuchWasLost) {
        LogRecorder log;
        store.SetDown(true);
        RoomStoreWorkerSettings settings = NoRetryInTime();
        settings.drainTime = 100ms;
        Start(settings);
        Apply("first");
        Apply("second");
        ASSERT_TRUE(WaitForCalls("apply", 1));
        // Returns although the next regular try is an hour away
        worker->Stop();
        Drain();
        EXPECT_EQ(Outcomes(), "1- 2-");
        LogEvent::Flush();
        EXPECT_NE(log.Find(LogLevel::Error, {"stopped with 2 writes not stored"}), nullptr);
    }

}  // namespace BECore::Tests
