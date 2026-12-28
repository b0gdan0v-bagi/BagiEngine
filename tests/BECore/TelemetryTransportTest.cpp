#include <Application/TelemetryTransport.h>
#include <BECore/Telemetry/Telemetry.h>
#include <BECore/TelemetryTestSupport.h>
#include <BECore/Threading/Mutex.h>
#include <Common/Printers.h>
#include <Common/Wait.h>
#include <RemoteControl/Socket.h>
#include <gtest/gtest.h>
#include <thread>

// The desktop's way to a receiver, against one on the loopback: what a request holds and what the channel makes of the answers

namespace BECore::Tests {
    namespace {

        using namespace std::chrono_literals;

        constexpr StringView kKey = "write-only-test-key";
        constexpr std::chrono::milliseconds kSlice{20};

        /// What the receiver does with a request it has read, besides answering with an HTTP status
        constexpr int kNoAnswer = 0;
        constexpr int kNeverAnswer = -1;

        /// A receiver on a loopback port that takes one connection after another, keeps what it reads and answers as told
        class Receiver {
        public:
            struct Request {
                String head;
                String body;

                [[nodiscard]] String Header(StringView name) const {
                    const String needle = Format("\r\n{}: ", name);
                    const size_t at = head.find(needle);
                    if (at == String::npos) {
                        return {};
                    }
                    const size_t start = at + needle.size();
                    return head.substr(start, head.find("\r\n", start) - start);
                }

                [[nodiscard]] String Line() const {
                    return head.substr(0, head.find("\r\n"));
                }
            };

            Receiver() {
                auto listener = Socket::Listen(0);
                EXPECT_TRUE(listener.has_value());
                if (listener) {
                    _listener = std::move(*listener);
                }
                _thread = std::thread([this] { Serve(); });
            }

            ~Receiver() {
                _stop = true;
                _thread.join();
            }

            [[nodiscard]] String Url() const {
                return Format("http://127.0.0.1:{}/telemetry/TestApp", _listener.GetLocalPort());
            }

            void Answer(int status) {
                _status = status;
            }

            [[nodiscard]] size_t Count() const {
                LockGuard lock(_mutex);
                return _requests.size();
            }

            [[nodiscard]] Request At(size_t position) const {
                LockGuard lock(_mutex);
                return _requests.at(position);
            }

        private:
            void Serve() {
                while (!_stop) {
                    auto peer = _listener.Accept(kSlice);
                    if (peer) {
                        Handle(*peer);
                        peer->Close();
                    }
                }
            }

            void Handle(Socket& peer) {
                peer.SetReceiveTimeout(kSlice);
                String buffered;
                Request request;
                const auto take = [&] {
                    Array<uint8_t, 4096> chunk;
                    const auto received = peer.Receive(Span<uint8_t>(chunk.data(), chunk.size()));
                    if (received) {
                        buffered.append(reinterpret_cast<const char*>(chunk.data()), *received);
                    }
                    return received.has_value() || received.error() == SocketError::TimedOut;
                };
                const bool read = WaitUntil([&] {
                    const bool open = take();
                    const size_t headEnd = buffered.find("\r\n\r\n");
                    if (headEnd != String::npos) {
                        request.head = buffered.substr(0, headEnd + 4);
                        const size_t bytes = StringUtils::ParseNumber<size_t>(request.Header("Content-Length")).value_or(0);
                        if (buffered.size() >= headEnd + 4 + bytes) {
                            request.body = buffered.substr(headEnd + 4, bytes);
                            return true;
                        }
                    }
                    return !open || _stop.load();
                });
                if (!read || request.body.empty()) {
                    return;
                }
                const int status = _status;
                {
                    LockGuard lock(_mutex);
                    _requests.push_back(std::move(request));
                }
                if (status == kNeverAnswer) {
                    WaitUntil([&] { return !take() || _stop.load(); });
                } else if (status != kNoAnswer) {
                    const String answer = Format("HTTP/1.1 {} Test\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", status);
                    EXPECT_TRUE(peer.SendAll(Span<const uint8_t>(reinterpret_cast<const uint8_t*>(answer.data()), answer.size())));
                    // The client closes first: closing on unread bytes would reset the answer away
                    WaitUntil([&] { return !take() || _stop.load(); });
                }
            }

            Socket _listener;
            std::atomic<bool> _stop{false};
            std::atomic<int> _status{200};
            mutable Mutex _mutex{BE_LOCK_SITE("Test receiver")};
            Vector<Request> _requests;
            std::thread _thread;
        };

        class TelemetryTransportTest : public ::testing::Test {
        protected:
            /// Granted, with the transport of the platform pointed at the receiver
            void OpenGranted(Telemetry& telemetry) {
                telemetry.Open(MakeTelemetryOptions(_clock));
                UniquePtr<ITelemetryTransport> transport = MakeTelemetryTransport(_receiver.Url(), kKey);
                ASSERT_TRUE(transport);
                telemetry.SetTransport(std::move(transport));
                telemetry.SetConsent(TelemetryConsent::Granted);
            }

            /// Updates the channel, its clock past every back-off each time, until @p done
            template <typename TPredicate>
            bool Pump(Telemetry& telemetry, TPredicate&& done) {
                return WaitUntil([&] {
                    telemetry.Update(_clock.now);
                    _clock.Advance(TelemetryLimits::kDefaultMaxRetryDelay);
                    return done();
                });
            }

            Receiver _receiver;
            TelemetryTestClock _clock;
        };

        /// The answer of a transport that is polled until it has one
        TelemetryPostResult Post(ITelemetryTransport& transport, const TelemetryPiece& piece) {
            transport.Start(piece);
            TelemetryPostResult result = TelemetryPostResult::Pending;
            EXPECT_TRUE(WaitUntil([&] {
                result = transport.Poll();
                return result != TelemetryPostResult::Pending;
            }));
            return result;
        }

    }  // namespace

    TEST_F(TelemetryTransportTest, EachKindGoesToItsAddressWithItsTypeTheKeyAndTheBytes) {
        const UniquePtr<ITelemetryTransport> transport = MakeTelemetryTransport(Format("{}/", _receiver.Url()), kKey);
        ASSERT_TRUE(transport);
        const String binary("\x89PNG\0\r\n\xff", 8);
        const Array<TelemetryPiece, 3> pieces{TelemetryPiece{.kind = TelemetryPieceKind::Events, .stream = "0123", .index = 0, .bytes = "{\"event\":\"start\"}\n"},
                                              TelemetryPiece{.kind = TelemetryPieceKind::Attachment, .stream = "0123", .index = 1, .bytes = binary},
                                              TelemetryPiece{.kind = TelemetryPieceKind::Forget, .stream = "0123", .index = 2, .bytes = "{\"install\":\"ab\"}\n"}};
        const Array<StringView, 3> types{"application/x-ndjson", "application/octet-stream", "application/json"};

        for (size_t i = 0; i < pieces.size(); ++i) {
            EXPECT_EQ(Post(*transport, pieces[i]), TelemetryPostResult::Sent);
            const Receiver::Request request = _receiver.At(i);
            EXPECT_EQ(request.Line(), Format("POST /telemetry/TestApp/0123/{} HTTP/1.1", i));
            EXPECT_EQ(request.Header("Content-Type"), types[i]);
            EXPECT_EQ(request.Header("Authorization"), Format("Bearer {}", kKey));
            EXPECT_EQ(request.body, pieces[i].bytes);
        }
    }

    TEST_F(TelemetryTransportTest, WhatWasRecordedOfflineArrivesOnceWhenTheReceiverIsBack) {
        Telemetry telemetry;
        OpenGranted(telemetry);
        _receiver.Answer(kNoAnswer);
        telemetry.Send(TelemetryTestLevel{.level = 1});
        telemetry.Flush();
        telemetry.Send(TelemetryTestLevel{.level = 2});
        telemetry.Flush();
        ASSERT_TRUE(Pump(telemetry, [&] { return _receiver.Count() >= 2; }));

        _receiver.Answer(200);
        ASSERT_TRUE(Pump(telemetry, [&] { return telemetry.GetSealedPieces().empty(); }));

        // The receiver stored what it answered 200 to: each address once
        const size_t count = _receiver.Count();
        ASSERT_GE(count, 4u);
        const Receiver::Request first = _receiver.At(count - 2);
        const Receiver::Request second = _receiver.At(count - 1);
        EXPECT_NE(first.Line(), second.Line());
        EXPECT_NE(first.body.find("\"level\":1"), String::npos) << first.body.c_str();
        EXPECT_NE(second.body.find("\"level\":2"), String::npos) << second.body.c_str();
    }

    TEST_F(TelemetryTransportTest, ALostAnswerPostsTheSameBytesAgain) {
        Telemetry telemetry;
        OpenGranted(telemetry);
        _receiver.Answer(kNoAnswer);
        telemetry.Send(TelemetryTestLevel{.level = 7});
        telemetry.Flush();
        ASSERT_TRUE(Pump(telemetry, [&] { return _receiver.Count() >= 1; }));
        _receiver.Answer(200);
        ASSERT_TRUE(Pump(telemetry, [&] { return telemetry.GetSealedPieces().empty(); }));

        const Receiver::Request lost = _receiver.At(0);
        const Receiver::Request again = _receiver.At(_receiver.Count() - 1);
        EXPECT_EQ(again.Line(), lost.Line());
        EXPECT_EQ(again.body, lost.body);
    }

    TEST_F(TelemetryTransportTest, ARefusedKeyKeepsThePieceAndABadRequestDropsIt) {
        Telemetry telemetry;
        OpenGranted(telemetry);
        _receiver.Answer(401);
        telemetry.Send(TelemetryTestLevel{.level = 1});
        telemetry.Flush();
        ASSERT_TRUE(Pump(telemetry, [&] { return _receiver.Count() >= 2; })) << "posted again";
        EXPECT_EQ(telemetry.GetSealedPieces().size(), 1u);
        EXPECT_EQ(telemetry.GetDroppedCount(), 0u);

        _receiver.Answer(400);
        ASSERT_TRUE(Pump(telemetry, [&] { return telemetry.GetSealedPieces().empty(); }));
        EXPECT_EQ(telemetry.GetDroppedCount(), 1u);
    }

    TEST_F(TelemetryTransportTest, WithoutConsentOnlyADeletionRequestIsSent) {
        Telemetry telemetry;
        OpenGranted(telemetry);
        const String install(telemetry.GetInstallId());
        telemetry.Send(TelemetryTestLevel{.level = 1});
        telemetry.Flush();
        telemetry.SetConsent(TelemetryConsent::Denied);
        telemetry.Update(_clock.now);
        EXPECT_FALSE(telemetry.GetNextUpdate().has_value()) << "nothing is due";
        EXPECT_EQ(_receiver.Count(), 0u);

        telemetry.RequestDeletion();
        ASSERT_TRUE(Pump(telemetry, [&] { return !telemetry.GetNextUpdate().has_value(); }));
        ASSERT_EQ(_receiver.Count(), 1u);
        EXPECT_EQ(_receiver.At(0).Header("Content-Type"), "application/json");
        EXPECT_EQ(_receiver.At(0).body, Format("{{\"install\":\"{}\"}}\n", install));
    }

    TEST_F(TelemetryTransportTest, DestroyingItDuringAPostReturns) {
        UniquePtr<ITelemetryTransport> transport = MakeTelemetryTransport(_receiver.Url(), kKey);
        ASSERT_TRUE(transport);
        _receiver.Answer(kNeverAnswer);
        transport->Start(TelemetryPiece{.stream = "0123", .bytes = "{}\n"});
        ASSERT_TRUE(WaitUntil([&] { return _receiver.Count() == 1; }));
        EXPECT_EQ(transport->Poll(), TelemetryPostResult::Pending);

        const auto before = std::chrono::steady_clock::now();
        transport.reset();
        EXPECT_LT(std::chrono::steady_clock::now() - before, kWaitLimit) << "the post's own deadline is longer";
    }

    TEST(ThreadedTelemetryTransportTest, ANewStartGivesUpThePostUnderWay) {
        std::atomic<int> started{0};
        ThreadedTelemetryTransport transport([&started](const TelemetryPiece& piece, const std::atomic<bool>& cancel) {
            ++started;
            if (piece.index == 0) {
                WaitUntil([&cancel] { return cancel.load(); });
                return TelemetryPostResult::Refused;
            }
            return TelemetryPostResult::Sent;
        });
        transport.Start(TelemetryPiece{.index = 0});
        ASSERT_TRUE(WaitUntil([&] { return started.load() == 1; }));
        EXPECT_EQ(Post(transport, TelemetryPiece{.index = 1}), TelemetryPostResult::Sent);
    }

    TEST(ThreadedTelemetryTransportTest, DestroyingItAbortsAgainUntilThePostReturns) {
        std::atomic<bool> posting{false};
        std::atomic<bool> aborted{false};
        std::atomic<int> aborts{0};
        {
            // Blocked as a call that reads no flag, and whose first abort comes too early to stop it
            ThreadedTelemetryTransport transport(
                [&](const TelemetryPiece&, const std::atomic<bool>&) {
                    posting = true;
                    aborted = WaitUntil([&aborts] { return aborts.load() >= 2; });
                    return TelemetryPostResult::Retry;
                },
                [&aborts] { ++aborts; });
            transport.Start(TelemetryPiece{});
            ASSERT_TRUE(WaitUntil([&] { return posting.load(); }));
        }
        EXPECT_TRUE(aborted.load()) << "the post returned by the wait limit, not by an abort";
    }

    TEST(ThreadedTelemetryTransportTest, ANewStartAbortsThePostUnderWayAndNothingElse) {
        std::atomic<bool> posting{false};
        std::atomic<int> aborts{0};
        {
            ThreadedTelemetryTransport transport(
                [&](const TelemetryPiece& piece, const std::atomic<bool>&) {
                    if (piece.index != 1) {
                        return TelemetryPostResult::Sent;
                    }
                    posting = true;
                    WaitUntil([&aborts] { return aborts.load() > 0; });
                    return TelemetryPostResult::Refused;
                },
                [&aborts] { ++aborts; });
            EXPECT_EQ(Post(transport, TelemetryPiece{.index = 0}), TelemetryPostResult::Sent);
            transport.Start(TelemetryPiece{.index = 1});
            ASSERT_TRUE(WaitUntil([&] { return posting.load(); }));
            EXPECT_EQ(aborts.load(), 0) << "nothing was under way at either start";
            EXPECT_EQ(Post(transport, TelemetryPiece{.index = 2}), TelemetryPostResult::Sent);
            EXPECT_EQ(aborts.load(), 1);
        }
        EXPECT_EQ(aborts.load(), 1) << "nothing was under way at the end";
    }

    TEST(PageTelemetryTransportTest, APostThePageDoesNotTakeIsTriedAgain) {
        PageTelemetryTransport transport("/telemetry/TestApp");
        transport.Start(TelemetryPiece{.stream = "0123", .bytes = "{}\n"});
        EXPECT_EQ(transport.Poll(), TelemetryPostResult::Retry);
    }

    TEST(MakeTelemetryTransportTest, ABuildThatMayNotPostHasNone) {
        EXPECT_FALSE(MakeTelemetryTransport("", kKey));
        EXPECT_FALSE(MakeTelemetryTransport("http://127.0.0.1:1/t", "")) << "a desktop needs the key";
        EXPECT_FALSE(MakeTelemetryTransport("http://example.com/t", kKey)) << "the key would cross the network in clear text";
        EXPECT_FALSE(MakeTelemetryTransport("example.com/t", kKey));
        EXPECT_FALSE(MakeTelemetryTransport("http://127.0.0.1:1/t?a=1", kKey));
    }

}  // namespace BECore::Tests
