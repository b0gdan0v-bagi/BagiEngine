#include <BECore/Rooms/FakeRoomTransport.h>
#include <BECore/Rooms/RoomMessageText.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/FrameWake.h>
#include <Common/EngineEnvironment.h>
#include <Common/FrameLoopHarness.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/Wait.h>
#include <RoomClient/RoomClient.h>
#include <chrono>
#include <gtest/gtest.h>
#if BE_WITH_REMOTE_CONTROL
#include <RoomServer/DemoCardGame.h>
#include <RoomServer/RoomWebSocketServer.h>
#endif

namespace BECore::Tests {

    namespace {

        using Kind = RoomClientEventKind;

        constexpr StringView kUrl = "ws://127.0.0.1:9000";
        constexpr StringView kRoom = "ABCDE";
        constexpr StringView kToken = "00112233445566778899aabbccddeeff";

        /// A RoomClient owned the way a game's component owns one, in a loop that runs on demand: every frame polls it and takes its events,
        /// and nothing else does
        class FrameNetworkDemandTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void Start(RoomClientSettings settings = {}) {
                settings.transportFactory = _transports.Factory();
                _client = MakeUnique<RoomClient>(std::move(settings));
                _loop.SetDraw([this] {
                    _client->Poll(_loop.Now());
                    _client->DrainEvents(_events);
                });
                ASSERT_TRUE(_loop.Settle());
            }

            /// What a real transport does after its thread or its callback has queued an event
            void Deliver() {
                WakeMainLoop();
                EXPECT_TRUE(_loop.Settle());
            }

            FakeLink& EnterRoom() {
                EXPECT_TRUE(_client->Host(kUrl, "cards", "Ann").has_value());
                EXPECT_EQ(_loop.Step(), FramePlanKind::Frame);
                FakeLink& link = _transports.Last();
                link.PushOpened();
                Deliver();
                link.PushText(JoinedText(kRoom, 1, kToken, 0, true));
                Deliver();
                EXPECT_TRUE(_client->IsInRoom());
                return link;
            }

            FakeTransports _transports;
            UniquePtr<RoomClient> _client;
            Vector<RoomClientEvent> _events;
            FrameLoopHarness _loop;  // last: its draw uses the members above
        };

    }  // namespace

    TEST_F(FrameNetworkDemandTest, AConnectThatNeverOpensTimesOutWhileTheLoopSleeps) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(_client->Host(kUrl, "cards", "Ann").has_value());  // between two frames, with no input behind it

        EXPECT_EQ(_loop.Step(), FramePlanKind::Frame);
        EXPECT_EQ(_loop.Run(14.0), FrameDemand::kSettleFrames);
        EXPECT_EQ(_client->GetState(), RoomClientState::Connecting);
        _loop.Run(2.0);

        EXPECT_EQ(_client->GetState(), RoomClientState::Disconnected);
        EXPECT_EQ(Back(_events).kind, Kind::Closed);
        EXPECT_EQ(Back(_events).code, RoomClientCloseReasons::kConnectTimeout);
    }

    TEST_F(FrameNetworkDemandTest, ThePingAndTheSilenceLimitFireWhileTheLoopSleeps) {
        ASSERT_NO_FATAL_FAILURE(Start());
        FakeLink& link = EnterRoom();
        ASSERT_EQ(link.sent.size(), 1u);

        EXPECT_EQ(_loop.Run(8.0), 0);
        EXPECT_EQ(_loop.Run(3.0), 1 + FrameDemand::kSettleFrames);
        ASSERT_EQ(link.sent.size(), 2u);
        const auto parsed = link.ParseSent(1);
        EXPECT_NE(SentAs<PingMessage>(parsed), nullptr);

        // One ping at a time: nothing more until the silence is too long
        EXPECT_EQ(_loop.Run(20.0), 0);
        EXPECT_FALSE(link.aborted);
        _loop.Run(5.0);

        EXPECT_TRUE(link.aborted);
        EXPECT_EQ(_client->GetState(), RoomClientState::Reconnecting);
        EXPECT_EQ(_transports.Count(), 2u);
    }

    TEST_F(FrameNetworkDemandTest, TheRetriesAndTheGiveUpFireWhileTheLoopSleeps) {
        RoomClientSettings settings;
        settings.reconnectGiveUp = std::chrono::seconds(20);
        ASSERT_NO_FATAL_FAILURE(Start(std::move(settings)));
        EnterRoom().PushClosed();
        Deliver();
        const int framesAtTheLoss = _loop.GetFrameCount();

        _loop.Run(1.0);
        ASSERT_EQ(_transports.Count(), 2u);
        // The attempt never opens: its connect timeout, then the next attempt
        _loop.Run(16.0);
        EXPECT_TRUE(_transports.At(1).aborted);
        EXPECT_EQ(_transports.Count(), 3u);
        EXPECT_EQ(_client->GetState(), RoomClientState::Reconnecting);
        _loop.Run(5.0);

        EXPECT_EQ(_client->GetState(), RoomClientState::Disconnected);
        EXPECT_EQ(Back(_events).code, RoomClientCloseReasons::kGaveUp);
        constexpr int kDeadlines = 4;  // two attempts, one connect timeout, the end
        EXPECT_LE(_loop.GetFrameCount() - framesAtTheLoss, kDeadlines * (1 + FrameDemand::kSettleFrames));
    }

    TEST_F(FrameNetworkDemandTest, ADisconnectBetweenFramesIsHandedOverAndThenNothingAsks) {
        ASSERT_NO_FATAL_FAILURE(Start());
        EnterRoom();

        _client->Disconnect();

        EXPECT_EQ(_loop.Step(), FramePlanKind::Frame);
        EXPECT_EQ(Back(_events).kind, Kind::Closed);
        ASSERT_TRUE(_loop.Settle());
        EXPECT_EQ(_loop.Run(60.0), 0);
    }

#if BE_WITH_REMOTE_CONTROL
    namespace {

        class FrameNetworkDemandSocketTest : public ::testing::Test {
        protected:
            void SetUp() override {
                ASSERT_TRUE(_registry.Register(SeatedGameInfo{"cards", DemoCardGame::kSeatCount}, [] { return MakeUnique<DemoCardGame>(); }));
                FrameWake::SetWaiter(&_waiter);
            }

            void TearDown() override {
                FrameWake::SetWaiter(nullptr);
                FrameWake::Consume();
            }

            /// Polls the client only after a wake, as a loop that sleeps does, until @p done; false when a wait ran into its time limit
            [[nodiscard]] bool PollOnWakes(RoomClient& client, FunctionRef<bool()> done) {
                while (!done()) {
                    const auto start = std::chrono::steady_clock::now();
                    FrameWake::Wait(kWaitLimit);
                    if (std::chrono::steady_clock::now() - start >= kWaitLimit) {
                        return false;
                    }
                    FrameWake::Consume();
                    client.Poll();
                }
                return true;
            }

            ConditionFrameWaiter _waiter;
            SeatedGameRegistry _registry;
        };

    }  // namespace

    TEST_F(FrameNetworkDemandSocketTest, WhatComesOverASocketEndsAWaitOfTheLoop) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "no worker thread";
#endif
        RoomWebSocketServer server(_registry, RoomServerSettings{});
        const auto port = server.Start();
        ASSERT_TRUE(port.has_value());
        RoomClient client;
        FrameWake::Consume();
        ASSERT_TRUE(client.Host(Format("ws://127.0.0.1:{}", *port), "cards", "Ann").has_value());

        EXPECT_TRUE(PollOnWakes(client, [&] { return client.IsInRoom() && !client.GetLobby().seats.empty(); })) << "the opening or the room's first messages woke nobody";
        ASSERT_TRUE(client.ChooseSeat(1).has_value());
        EXPECT_TRUE(PollOnWakes(client, [&] { return client.GetLobby().seats.size() > 1 && client.GetLobby().seats[1].kind == SeatKind::Human; })) << "a message woke nobody";
        server.Stop();
        EXPECT_TRUE(PollOnWakes(client, [&] { return client.GetState() == RoomClientState::Reconnecting; })) << "the end of the connection woke nobody";
    }
#endif

}  // namespace BECore::Tests
