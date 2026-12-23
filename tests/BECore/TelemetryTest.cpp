#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Format/Format.h>
#include <BECore/Telemetry/Telemetry.h>
#include <BECore/TelemetryTestSupport.h>
#include <BECore/Utils/EngineVersion.h>
#include <Common/AllocCheck.h>
#include <Generated/TelemetryTestSupport.gen.hpp>
#include <SDL3/SDL_platform.h>
#include <gtest/gtest.h>

namespace BECore::Tests {
    namespace {

        using std::chrono::milliseconds;

        /// The lines of a piece without their newlines
        Vector<StringView> Lines(StringView bytes) {
            Vector<StringView> lines;
            while (!bytes.empty()) {
                const size_t end = bytes.find('\n');
                EXPECT_NE(end, StringView::npos) << "a line without a newline";
                if (end == StringView::npos) {
                    break;
                }
                lines.push_back(bytes.substr(0, end));
                bytes.remove_prefix(end + 1);
            }
            return lines;
        }

        int64_t NumberIn(StringView line, StringView key) {
            JsonTape tape;
            EXPECT_TRUE(tape.Parse(line).has_value());
            const auto found = JsonView(tape, 0).Find(key);
            EXPECT_TRUE(found.has_value());
            return found ? found->AsInt64().value_or(-1) : -1;
        }

        /// The `level` numbers of the events of a piece, in order
        void AppendLevels(StringView bytes, Vector<int64_t>& levels) {
            const Vector<StringView> lines = Lines(bytes);
            for (size_t i = 1; i < lines.size(); ++i) {
                JsonTape tape;
                ASSERT_TRUE(tape.Parse(lines[i]).has_value());
                const auto data = JsonView(tape, 0).Find("data");
                ASSERT_TRUE(data.has_value());
                levels.push_back(data->Find("level")->AsInt64().value_or(-1));
            }
        }

        constexpr TelemetryLimits kSmallPieces{.pieceBytes = 512};

        /// Updates until nothing is due at the time of the clock
        void Pump(Telemetry& telemetry, const TelemetryTestClock& clock) {
            constexpr int kEnough = 100;
            for (int i = 0; i < kEnough; ++i) {
                telemetry.Update(clock.now);
            }
        }

        /// A granted channel with a fake receiver
        struct SendingChannel {
            explicit SendingChannel(const TelemetryLimits& limits = {}) {
                telemetry.Open(MakeTelemetryOptions(clock, limits));
                telemetry.SetConsent(TelemetryConsent::Granted);
                fake = &SetFakeTransport(telemetry);
            }

            void SendLevels(int count) {
                for (int i = 0; i < count; ++i) {
                    telemetry.Send(TelemetryTestLevel{.level = i});
                }
            }

            /// How long after now the next Update is due
            std::chrono::milliseconds DueIn() const {
                const auto due = telemetry.GetNextUpdate();
                EXPECT_TRUE(due.has_value());
                return due ? std::chrono::duration_cast<std::chrono::milliseconds>(*due - clock.now) : std::chrono::milliseconds{-1};
            }

            TelemetryTestClock clock;
            Telemetry telemetry;
            FakeTelemetryTransport* fake = nullptr;
        };

    }  // namespace

    TEST(TelemetryTest, PieceBytes) {
        TelemetryTestClock clock;
        Telemetry telemetry;
        telemetry.Open(MakeTelemetryOptions(clock));
        telemetry.SetConsent(TelemetryConsent::Granted);

        telemetry.Send(TelemetryTestLevel{.level = 3, .name = "a \"b\"\n"});
        clock.Advance(milliseconds(1500));
        telemetry.Send(TelemetryTestLevel{.level = 4});
        telemetry.Flush();

        ASSERT_EQ(telemetry.GetSealedPieces().size(), 1u);
        const TelemetryPiece& piece = telemetry.GetSealedPieces()[0];
        EXPECT_EQ(piece.index, 0u);
        EXPECT_EQ(piece.events, 2u);
        EXPECT_EQ(StringView(piece.stream), telemetry.GetStreamId());
        const String expected = Format("{{\"event\":\"start\",\"version\":1,\"stream\":\"{}\",\"index\":0,\"install\":\"{}\",\"app\":\"TestApp\",\"appVersion\":\"1.2.3\","
                                       "\"engine\":\"{}\",\"platform\":\"{}\",\"started\":{},\"dropped\":0}}\n"
                                       "{{\"event\":\"TelemetryTestLevel\",\"t\":0.0,\"data\":{{\"level\":3,\"name\":\"a \\\"b\\\"\\n\"}}}}\n"
                                       "{{\"event\":\"TelemetryTestLevel\",\"t\":1.5,\"data\":{{\"level\":4,\"name\":\"\"}}}}\n",
                                       telemetry.GetStreamId(), telemetry.GetInstallId(), kEngineVersion, SDL_GetPlatform(), telemetry.GetStartedUnixSeconds());
        EXPECT_EQ(StringView(piece.bytes), StringView(expected));
    }

    TEST(TelemetryTest, IdsAreLowerCaseHexAndPerChannel) {
        TelemetryTestClock clock;
        Telemetry first;
        Telemetry second;
        first.Open(MakeTelemetryOptions(clock));
        first.SetConsent(TelemetryConsent::Granted);
        for (const StringView id : {first.GetStreamId(), first.GetInstallId()}) {
            EXPECT_EQ(id.size(), 32u);
            EXPECT_EQ(id.find_first_not_of("0123456789abcdef"), StringView::npos);
        }
        EXPECT_NE(first.GetStreamId(), second.GetStreamId());
    }

    TEST(TelemetryTest, FullPiecesAreSealedInOrder) {
        TelemetryTestClock clock;
        Telemetry telemetry;
        telemetry.Open(MakeTelemetryOptions(clock, kSmallPieces));
        telemetry.SetConsent(TelemetryConsent::Granted);

        constexpr int64_t kEvents = 30;
        for (int64_t i = 0; i < kEvents; ++i) {
            telemetry.Send(TelemetryTestLevel{.level = static_cast<int32_t>(i)});
        }
        telemetry.Flush();

        const auto pieces = telemetry.GetSealedPieces();
        ASSERT_GE(pieces.size(), 2u);
        Vector<int64_t> levels;
        for (size_t i = 0; i < pieces.size(); ++i) {
            EXPECT_LE(pieces[i].bytes.size(), kSmallPieces.pieceBytes);
            EXPECT_EQ(pieces[i].index, i);
            EXPECT_EQ(NumberIn(Lines(pieces[i].bytes).front(), "index"), static_cast<int64_t>(i));
            AppendLevels(pieces[i].bytes, levels);
        }
        ASSERT_EQ(levels.size(), static_cast<size_t>(kEvents));
        for (int64_t i = 0; i < kEvents; ++i) {
            EXPECT_EQ(levels[i], i);
        }
        EXPECT_EQ(telemetry.GetDroppedCount(), 0u);
    }

    TEST(TelemetryTest, NothingIsRecordedWithoutConsent) {
        TelemetryTestClock clock;
        Telemetry telemetry;
        telemetry.Send(TelemetryTestLevel{});
        telemetry.SetConsent(TelemetryConsent::Granted);
        EXPECT_EQ(telemetry.GetConsent(), TelemetryConsent::NotAsked) << "a channel that is not open takes no consent";

        telemetry.Open(MakeTelemetryOptions(clock));
        telemetry.Send(TelemetryTestLevel{});
        telemetry.SetConsent(TelemetryConsent::Denied);
        telemetry.Send(TelemetryTestLevel{});
        telemetry.Flush();
        EXPECT_TRUE(telemetry.GetSealedPieces().empty());
        EXPECT_TRUE(telemetry.GetInstallId().empty());
    }

    TEST(TelemetryTest, DenyDropsWhatIsQueued) {
        TelemetryTestClock clock;
        Telemetry telemetry;
        telemetry.Open(MakeTelemetryOptions(clock));
        telemetry.SetConsent(TelemetryConsent::Granted);
        telemetry.Send(TelemetryTestLevel{.level = 1});
        telemetry.Flush();
        telemetry.Send(TelemetryTestLevel{.level = 2});

        telemetry.SetConsent(TelemetryConsent::Denied);
        telemetry.Flush();
        EXPECT_TRUE(telemetry.GetSealedPieces().empty());
    }

    TEST(TelemetryTest, TheCapDropsTheOldestPieceAndCountsItsEvents) {
        TelemetryTestClock clock;
        Telemetry telemetry;
        constexpr TelemetryLimits kLimits{.pieceBytes = 512, .storedBytes = 1200};
        telemetry.Open(MakeTelemetryOptions(clock, kLimits));
        telemetry.SetConsent(TelemetryConsent::Granted);

        constexpr uint64_t kEvents = 60;
        for (uint64_t i = 0; i < kEvents; ++i) {
            telemetry.Send(TelemetryTestLevel{.level = static_cast<int32_t>(i)});
        }
        telemetry.Flush();

        size_t storedBytes = 0;
        uint64_t storedEvents = 0;
        for (const TelemetryPiece& piece : telemetry.GetSealedPieces()) {
            storedBytes += piece.bytes.size();
            storedEvents += piece.events;
        }
        EXPECT_LE(storedBytes, kLimits.storedBytes);
        ASSERT_FALSE(telemetry.GetSealedPieces().empty());
        EXPECT_GT(telemetry.GetSealedPieces().front().index, 0u) << "the oldest pieces went";
        EXPECT_EQ(storedEvents + telemetry.GetDroppedCount(), kEvents);
        EXPECT_GT(NumberIn(Lines(telemetry.GetSealedPieces().back().bytes).front(), "dropped"), 0);
    }

    TEST(TelemetryTest, ALineTooLongForAPieceIsDroppedAndCounted) {
        TelemetryTestClock clock;
        Telemetry telemetry;
        telemetry.Open(MakeTelemetryOptions(clock, kSmallPieces));
        telemetry.SetConsent(TelemetryConsent::Granted);

        const TelemetryTestLevel huge{.name = String(kSmallPieces.pieceBytes, 'x')};
        telemetry.Send(huge);
        EXPECT_EQ(telemetry.GetDroppedCount(), 1u);
        telemetry.Send(TelemetryTestLevel{.level = 1});
        telemetry.Send(huge);
        telemetry.Send(TelemetryTestLevel{.level = 2});
        telemetry.Flush();
        EXPECT_EQ(telemetry.GetDroppedCount(), 2u);

        Vector<int64_t> levels;
        for (const TelemetryPiece& piece : telemetry.GetSealedPieces()) {
            EXPECT_LE(piece.bytes.size(), kSmallPieces.pieceBytes);
            AppendLevels(piece.bytes, levels);
        }
        EXPECT_EQ(levels, (Vector<int64_t>{1, 2}));
    }

    TEST(TelemetryTest, OfflineThenOnlineDeliversEachPieceOnceInOrder) {
        SendingChannel channel(kSmallPieces);
        channel.SendLevels(30);
        channel.telemetry.Flush();
        const size_t pieces = channel.telemetry.GetSealedPieces().size();
        ASSERT_GE(pieces, 3u);

        channel.fake->answer = TelemetryPostResult::Retry;
        Pump(channel.telemetry, channel.clock);
        channel.clock.Advance(TelemetryLimits::kDefaultFirstRetryDelay);
        Pump(channel.telemetry, channel.clock);
        EXPECT_TRUE(channel.fake->delivered.empty());
        EXPECT_EQ(channel.telemetry.GetSealedPieces().size(), pieces);
        ASSERT_EQ(channel.fake->posts.size(), 2u) << "one post per wait";
        EXPECT_EQ(channel.fake->posts[0].bytes, channel.fake->posts[1].bytes);

        channel.fake->answer = TelemetryPostResult::Sent;
        channel.clock.Advance(TelemetryLimits::kDefaultMaxRetryDelay);
        Pump(channel.telemetry, channel.clock);
        ASSERT_EQ(channel.fake->delivered.size(), pieces);
        for (size_t i = 0; i < pieces; ++i) {
            EXPECT_EQ(channel.fake->delivered[i].index, i);
            EXPECT_EQ(StringView(channel.fake->delivered[i].stream), channel.telemetry.GetStreamId());
        }
        EXPECT_EQ(channel.fake->delivered[0].bytes, channel.fake->posts[0].bytes);
        EXPECT_TRUE(channel.telemetry.GetSealedPieces().empty());
        EXPECT_FALSE(channel.telemetry.GetNextUpdate().has_value());
    }

    TEST(TelemetryTest, TheFlushIntervalSealsTheOpenPiece) {
        SendingChannel channel;
        EXPECT_FALSE(channel.telemetry.GetNextUpdate().has_value());
        channel.SendLevels(1);
        channel.clock.Advance(milliseconds(1000));
        channel.SendLevels(1);
        EXPECT_EQ(channel.DueIn(), TelemetryLimits::kDefaultFlushInterval - milliseconds(1000)) << "counted from the first event";

        channel.clock.Advance(channel.DueIn() - milliseconds(1));
        Pump(channel.telemetry, channel.clock);
        EXPECT_TRUE(channel.fake->posts.empty());

        channel.clock.Advance(milliseconds(1));
        Pump(channel.telemetry, channel.clock);
        ASSERT_EQ(channel.fake->delivered.size(), 1u);
        EXPECT_EQ(Lines(channel.fake->delivered[0].bytes).size(), 3u);
    }

    TEST(TelemetryTest, APendingPostIsReadAgainLater) {
        SendingChannel channel;
        channel.fake->answer = TelemetryPostResult::Pending;
        channel.SendLevels(1);
        channel.telemetry.Flush();
        Pump(channel.telemetry, channel.clock);
        EXPECT_EQ(channel.fake->posts.size(), 1u);
        EXPECT_EQ(channel.DueIn(), Telemetry::kPostPollInterval);
    }

    TEST(TelemetryTest, TheRetryDelayDoublesUpToItsBound) {
        SendingChannel channel;
        channel.fake->answer = TelemetryPostResult::Retry;
        channel.SendLevels(1);
        channel.telemetry.Flush();

        std::chrono::seconds expected = TelemetryLimits::kDefaultFirstRetryDelay;
        for (int attempt = 0; attempt < 10; ++attempt) {
            Pump(channel.telemetry, channel.clock);
            EXPECT_EQ(channel.DueIn(), expected) << "after attempt " << attempt;
            channel.clock.Advance(channel.DueIn());
            expected = std::min(expected * 2, TelemetryLimits::kDefaultMaxRetryDelay);
        }
        EXPECT_EQ(expected, TelemetryLimits::kDefaultMaxRetryDelay);
    }

    TEST(TelemetryTest, ARefusedPieceIsDroppedAndCounted) {
        SendingChannel channel;
        channel.fake->answer = TelemetryPostResult::Refused;
        channel.SendLevels(3);
        channel.telemetry.Flush();
        Pump(channel.telemetry, channel.clock);
        EXPECT_EQ(channel.fake->posts.size(), 1u);
        EXPECT_TRUE(channel.telemetry.GetSealedPieces().empty());
        EXPECT_EQ(channel.telemetry.GetDroppedCount(), 3u);
    }

    TEST(TelemetryTest, ThePieceWithTheTransportIsNotPushedOut) {
        SendingChannel channel(TelemetryLimits{.pieceBytes = 512, .storedBytes = 1200});
        channel.fake->answer = TelemetryPostResult::Pending;
        channel.SendLevels(1);
        channel.telemetry.Flush();
        Pump(channel.telemetry, channel.clock);
        channel.SendLevels(60);
        channel.telemetry.Flush();
        EXPECT_GT(channel.telemetry.GetDroppedCount(), 0u);
        EXPECT_EQ(channel.telemetry.GetSealedPieces().front().index, 0u);

        channel.fake->answer = TelemetryPostResult::Sent;
        Pump(channel.telemetry, channel.clock);
        EXPECT_EQ(channel.fake->delivered.front().index, 0u);
        EXPECT_TRUE(channel.telemetry.GetSealedPieces().empty());
    }

    TEST(TelemetryTest, TheBackgroundStartsThePostThatIsDue) {
        SendingChannel channel;
        channel.fake->answer = TelemetryPostResult::Pending;
        channel.SendLevels(1);
        channel.telemetry.EnterBackground();
        ASSERT_EQ(channel.fake->posts.size(), 1u) << "with no Update";
        channel.telemetry.EnterBackground();
        EXPECT_EQ(channel.fake->posts.size(), 1u) << "one is in flight";

        channel.fake->answer = TelemetryPostResult::Retry;
        channel.telemetry.Update(channel.clock.now);
        channel.telemetry.EnterBackground();
        EXPECT_EQ(channel.fake->posts.size(), 1u) << "the back-off runs";
    }

    TEST(TelemetryTest, PiecesWaitWithoutATransport) {
        TelemetryTestClock clock;
        Telemetry telemetry;
        telemetry.Open(MakeTelemetryOptions(clock));
        telemetry.SetConsent(TelemetryConsent::Granted);
        telemetry.Send(TelemetryTestLevel{});
        telemetry.Flush();
        telemetry.Update(clock.now);
        EXPECT_EQ(telemetry.GetSealedPieces().size(), 1u);
        EXPECT_FALSE(telemetry.GetNextUpdate().has_value());
    }

    TEST(TelemetryTest, WhatAnHttpAnswerMeans) {
        for (const int status : {200, 204}) {
            EXPECT_EQ(TelemetryPostResultForHttp(status), TelemetryPostResult::Sent) << status;
        }
        for (const int status : {0, 301, 302, 307, 401, 403, 404, 429, 500, 503}) {
            EXPECT_EQ(TelemetryPostResultForHttp(status), TelemetryPostResult::Retry) << status;
        }
        for (const int status : {400, 409, 411, 413}) {
            EXPECT_EQ(TelemetryPostResultForHttp(status), TelemetryPostResult::Refused) << status;
        }
    }

    TEST(TelemetryTest, AnUpdateWithNothingDueAllocatesNothing) {
        SendingChannel channel;
        channel.SendLevels(1);
        channel.telemetry.Update(channel.clock.now);

        ExpectNoAllocations([&] {
            channel.telemetry.Update(channel.clock.now);
            EXPECT_TRUE(channel.telemetry.GetNextUpdate().has_value());
        });
    }

    TEST(TelemetryTest, AWarmSendAllocatesNothing) {
        TelemetryTestClock clock;
        Telemetry telemetry;
        telemetry.Open(MakeTelemetryOptions(clock));
        telemetry.SetConsent(TelemetryConsent::Granted);
        const TelemetryTestLevel record{.level = 7, .name = "a name too long to sit inside the string object itself"};
        telemetry.Send(record);

        ExpectNoAllocations([&] {
            telemetry.Send(record);
            clock.Advance(milliseconds(10));
            telemetry.Send(record);
        });
    }

}  // namespace BECore::Tests
