#include <Common/Wait.h>
#include <RemoteControl/Socket.h>
#include <gtest/gtest.h>
#include <thread>

#ifdef PLATFORM_WINDOWS
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace BECore::Tests {

    namespace {

        using namespace std::chrono_literals;

        /// Time for a thread that has said it is about to call to get into the call
        constexpr std::chrono::milliseconds kEnterPause{100};

        /// A connected pair: the client end and the end the server accepted
        struct SocketPair {
            Socket client;
            Socket accepted;
        };

        void MakePair(SocketPair& pair) {
            auto listener = Socket::Listen(0);
            ASSERT_TRUE(listener.has_value());
            auto client = Socket::Connect(listener->GetLocalPort());
            ASSERT_TRUE(client.has_value());
            auto accepted = listener->Accept(kWaitLimit);
            ASSERT_TRUE(accepted.has_value());
            pair.client = std::move(*client);
            pair.accepted = std::move(*accepted);
        }

#ifndef PLATFORM_WINDOWS
        /// The descriptor limit of the process is @p limit while the object lives
        class DescriptorLimit {
        public:
            explicit DescriptorLimit(rlim_t limit) {
                if (getrlimit(RLIMIT_NOFILE, &_saved) == 0) {
                    rlimit lowered = _saved;
                    lowered.rlim_cur = limit;
                    _lowered = setrlimit(RLIMIT_NOFILE, &lowered) == 0;
                }
            }

            ~DescriptorLimit() {
                if (_lowered) {
                    setrlimit(RLIMIT_NOFILE, &_saved);
                }
            }

            DescriptorLimit(const DescriptorLimit&) = delete;
            DescriptorLimit& operator=(const DescriptorLimit&) = delete;

            [[nodiscard]] bool IsLowered() const {
                return _lowered;
            }

        private:
            rlimit _saved{};
            bool _lowered = false;
        };

        /// The descriptors of the process that are IPv4 sockets with the local port @p port: a Socket does not tell its own
        Vector<int> DescriptorsOfPort(uint16_t port) {
            constexpr int kSearched = 1024;
            Vector<int> found;
            for (int descriptor = 0; descriptor < kSearched; ++descriptor) {
                sockaddr_in address{};
                socklen_t size = sizeof(address);
                if (getsockname(descriptor, reinterpret_cast<sockaddr*>(&address), &size) == 0 && address.sin_family == AF_INET && ntohs(address.sin_port) == port) {
                    found.push_back(descriptor);
                }
            }
            return found;
        }
#endif

    }  // namespace

    // Winsock does not wake a blocked recv() on shutdown(), so Windows waits in slices (Socket.h)
    TEST(SocketTest, ShutdownBothWakesAReceiveThatWaits) {
        SocketPair pair;
        ASSERT_NO_FATAL_FAILURE(MakePair(pair));

        std::atomic<bool> started{false};
        std::atomic<bool> ended{false};
        std::atomic<bool> closed{false};
        std::thread reader([&] {
            Array<uint8_t, 16> buffer;
            started = true;
            const auto received = pair.accepted.Receive(Span<uint8_t>(buffer.data(), buffer.size()));
            closed = !received && received.error() == SocketError::Closed;
            ended = true;
        });

        EXPECT_TRUE(WaitUntil([&] { return started.load(); }));
        std::this_thread::sleep_for(kEnterPause);  // the peer sends nothing and stays open
        EXPECT_FALSE(ended.load());
        pair.accepted.ShutdownBoth();

        const bool woke = WaitUntil([&] { return ended.load(); });
        if (!woke) {
            pair.client.Close();  // let the test end even when the wake-up is broken
        }
        reader.join();
        EXPECT_TRUE(woke) << "Receive() was not woken by ShutdownBoth()";
        EXPECT_TRUE(closed.load());
    }

    TEST(SocketTest, ShutdownBothWakesASendThatWaitsForTheReader) {
        SocketPair pair;
        ASSERT_NO_FATAL_FAILURE(MakePair(pair));

        // The peer never reads, so the buffers fill up and the send has to wait
        std::atomic<bool> started{false};
        std::atomic<bool> ended{false};
        std::atomic<bool> sent{true};
        std::atomic<int> blocks{0};
        std::thread writer([&] {
            const Vector<uint8_t> block(64 * 1024, 0x5A);
            started = true;
            for (int i = 0; i < 4096 && sent; ++i) {
                sent = pair.accepted.SendAll(Span<const uint8_t>(block.data(), block.size()));
                ++blocks;
            }
            ended = true;
        });

        // The send waits once the count of sent blocks stands still
        EXPECT_TRUE(WaitUntil([&] {
            const int before = blocks.load();
            std::this_thread::sleep_for(kEnterPause);
            return started.load() && blocks.load() == before;
        }));
        EXPECT_FALSE(ended.load());
        pair.accepted.ShutdownBoth();

        const bool woke = WaitUntil([&] { return ended.load(); });
        if (!woke) {
            pair.client.Close();
        }
        writer.join();
        EXPECT_TRUE(woke) << "SendAll() was not woken by ShutdownBoth()";
        EXPECT_FALSE(sent.load());
    }

    TEST(SocketTest, TrySendReachesThePeer) {
        SocketPair pair;
        ASSERT_NO_FATAL_FAILURE(MakePair(pair));
        ASSERT_TRUE(pair.client.TrySend(AsBytes("bye")));

        pair.accepted.SetReceiveTimeout(kWaitLimit);
        String received;
        Array<uint8_t, 16> buffer;
        while (received.size() < 3) {
            const auto count = pair.accepted.Receive(Span<uint8_t>(buffer.data(), buffer.size()));
            ASSERT_TRUE(count.has_value());
            received.append(reinterpret_cast<const char*>(buffer.data()), *count);
        }
        EXPECT_EQ(StringView(received), StringView("bye"));
    }

    TEST(SocketTest, TrySendDoesNotWaitForAPeerThatDoesNotRead) {
        SocketPair pair;
        ASSERT_NO_FATAL_FAILURE(MakePair(pair));

        std::atomic<bool> ended{false};
        std::atomic<bool> taken{true};
        std::thread writer([&] {
            const Vector<uint8_t> block(64 * 1024, 0x5A);
            for (int i = 0; i < 4096 && taken; ++i) {
                taken = pair.accepted.TrySend(Span<const uint8_t>(block.data(), block.size()));
            }
            ended = true;
        });

        const bool returned = WaitUntil([&] { return ended.load(); });
        if (!returned) {
            pair.accepted.ShutdownBoth();  // lets the test end when the send waits
        }
        writer.join();
        EXPECT_TRUE(returned) << "TrySend() waited for the peer";
        EXPECT_FALSE(taken.load()) << "the buffers never filled";
    }

    TEST(SocketTest, ReceiveTimesOutWhenNothingComes) {
        SocketPair pair;
        ASSERT_NO_FATAL_FAILURE(MakePair(pair));

        ASSERT_TRUE(pair.accepted.SetReceiveTimeout(80ms));
        Array<uint8_t, 16> buffer;
        const auto before = std::chrono::steady_clock::now();
        const auto received = pair.accepted.Receive(Span<uint8_t>(buffer.data(), buffer.size()));
        const auto waited = std::chrono::steady_clock::now() - before;

        ASSERT_FALSE(received.has_value());
        EXPECT_EQ(received.error(), SocketError::TimedOut);
        EXPECT_GE(waited, 60ms);
    }

    TEST(SocketTest, ReceiveReturnsWhatArrivedAndSeesTheEndOfTheStream) {
        SocketPair pair;
        ASSERT_NO_FATAL_FAILURE(MakePair(pair));

        const Array<uint8_t, 3> bytes = {1, 2, 3};
        ASSERT_TRUE(pair.client.SendAll(Span<const uint8_t>(bytes.data(), bytes.size())));
        Array<uint8_t, 16> buffer;
        const auto received = pair.accepted.Receive(Span<uint8_t>(buffer.data(), buffer.size()));
        ASSERT_TRUE(received.has_value());
        EXPECT_EQ(*received, 3u);

        pair.client.Close();
        const auto ended = pair.accepted.Receive(Span<uint8_t>(buffer.data(), buffer.size()));
        ASSERT_FALSE(ended.has_value());
        EXPECT_EQ(ended.error(), SocketError::Closed);
    }

    TEST(SocketTest, AnyAddressListenerAcceptsALoopbackClientAndTellsItsAddress) {
        auto listener = Socket::Listen(0, SocketBind::AnyAddress);
        ASSERT_TRUE(listener.has_value());
        ASSERT_NE(listener->GetLocalPort(), 0u);
        auto client = Socket::Connect(listener->GetLocalPort());
        ASSERT_TRUE(client.has_value());

        String peerAddress;
        auto accepted = listener->Accept(kWaitLimit, &peerAddress);
        ASSERT_TRUE(accepted.has_value());
        EXPECT_EQ(peerAddress, "127.0.0.1");
        EXPECT_TRUE(accepted->IsValid());
    }

    TEST(SocketTest, DefaultListenerBindsTheLoopbackAndAcceptsWithoutAPeerAddress) {
        auto listener = Socket::Listen(0);
        ASSERT_TRUE(listener.has_value());
        ASSERT_NE(listener->GetLocalPort(), 0u);
        auto client = Socket::Connect(listener->GetLocalPort());
        ASSERT_TRUE(client.has_value());

        auto accepted = listener->Accept(kWaitLimit);  // peerAddress is optional
        ASSERT_TRUE(accepted.has_value());
        EXPECT_TRUE(accepted->IsValid());
    }

    TEST(SocketTest, ListenOnATakenPortNamesTheAddressInTheError) {
        auto first = Socket::Listen(0, SocketBind::AnyAddress);
        ASSERT_TRUE(first.has_value());
        const auto second = Socket::Listen(first->GetLocalPort(), SocketBind::AnyAddress);
        ASSERT_FALSE(second.has_value());
        EXPECT_NE(second.error().find("0.0.0.0"), String::npos);
    }

    TEST(SocketTest, ConnectByIPv4LiteralAndByNameReachesTheListener) {
        auto listener = Socket::Listen(0);
        ASSERT_TRUE(listener.has_value());
        const uint16_t port = listener->GetLocalPort();

        for (const char* host : {"127.0.0.1", "localhost"}) {
            auto client = Socket::Connect(host, port, kWaitLimit);
            ASSERT_TRUE(client.has_value()) << host << ": " << client.error().c_str();
            auto accepted = listener->Accept(kWaitLimit);
            ASSERT_TRUE(accepted.has_value()) << host;

            const Array<uint8_t, 2> bytes = {7, 9};
            ASSERT_TRUE(client->SendAll(Span<const uint8_t>(bytes.data(), bytes.size())));
            Array<uint8_t, 8> buffer;
            const auto received = accepted->Receive(Span<uint8_t>(buffer.data(), buffer.size()));
            ASSERT_TRUE(received.has_value()) << host;
            EXPECT_EQ(*received, 2u);
        }
    }

    TEST(SocketTest, ConnectToAClosedPortNamesHostAndPort) {
        // A port that was in use a moment ago: another test that binds the freed port before the connect would make this pass for the wrong reason; that clash is rare enough to accept
        uint16_t closedPort = 0;
        {
            auto listener = Socket::Listen(0);
            ASSERT_TRUE(listener.has_value());
            closedPort = listener->GetLocalPort();
        }
        const auto client = Socket::Connect("127.0.0.1", closedPort, kWaitLimit);
        ASSERT_FALSE(client.has_value());
        EXPECT_NE(client.error().find(Format("127.0.0.1:{}", closedPort)), String::npos) << client.error().c_str();
    }

    TEST(SocketTest, ConnectToAnUnresolvableNameIsAnErrorThatNamesTheHost) {
        // `.invalid` never resolves, and without a resolver the lookup fails all the same: either way the error names the host
        const auto client = Socket::Connect("nonexistent.invalid", 80, kWaitLimit);
        ASSERT_FALSE(client.has_value());
        EXPECT_NE(client.error().find("nonexistent.invalid"), String::npos) << client.error().c_str();
    }

    TEST(SocketTest, ConnectWithTheCancelFlagAlreadySetReturnsCancelledAndConnectsNothing) {
        auto listener = Socket::Listen(0);
        ASSERT_TRUE(listener.has_value());
        const std::atomic<bool> cancel{true};

        const auto client = Socket::Connect("127.0.0.1", listener->GetLocalPort(), kWaitLimit, &cancel);
        ASSERT_FALSE(client.has_value());
        EXPECT_NE(client.error().find("cancelled"), String::npos) << client.error().c_str();
        const auto accepted = listener->Accept(100ms);
        ASSERT_FALSE(accepted.has_value());
        EXPECT_EQ(accepted.error(), SocketError::TimedOut);
    }

    TEST(SocketTest, ConnectWithAClearCancelFlagStillConnects) {
        auto listener = Socket::Listen(0);
        ASSERT_TRUE(listener.has_value());
        const std::atomic<bool> cancel{false};

        const auto client = Socket::Connect("127.0.0.1", listener->GetLocalPort(), kWaitLimit, &cancel);
        EXPECT_TRUE(client.has_value());
    }

    // Unread data at the close turns the end of the stream into a reset, which on Windows destroys what the peer has not read yet
    TEST(SocketTest, FinishSendingKeepsTheLastBytesOfAPeerThatIsStillSending) {
        SocketPair pair;
        ASSERT_NO_FATAL_FAILURE(MakePair(pair));
        constexpr StringView kLastWords = "bye";
        const String flood(64 * 1024, 'x');

        ASSERT_TRUE(pair.client.SendAll(AsBytes(flood)));
        ASSERT_TRUE(pair.accepted.SendAll(AsBytes(kLastWords)));
        pair.client.FinishSending(0ms);  // ends the flood, so the wait below ends with the stream and not with its limit
        pair.accepted.FinishSending(kWaitLimit);
        pair.accepted.Close();

        String received;
        Array<uint8_t, 16> buffer;
        pair.client.SetReceiveTimeout(kWaitLimit);
        for (;;) {
            const auto count = pair.client.Receive(Span<uint8_t>(buffer.data(), buffer.size()));
            if (!count) {
                EXPECT_EQ(count.error(), SocketError::Closed);
                break;
            }
            received.append(reinterpret_cast<const char*>(buffer.data()), *count);
        }
        EXPECT_EQ(StringView(received), kLastWords);
    }

    TEST(SocketTest, FinishSendingEndsWhenThePeerCloses) {
        SocketPair pair;
        ASSERT_NO_FATAL_FAILURE(MakePair(pair));
        pair.client.Close();

        const auto started = std::chrono::steady_clock::now();
        pair.accepted.FinishSending(kWaitLimit);
        EXPECT_LT(std::chrono::steady_clock::now() - started, kWaitLimit);
    }

    TEST(SocketTest, OnlyAListenerThatCannotBeUsedAnyMoreIsBroken) {
#ifdef PLATFORM_WINDOWS
        for (const int error : {WSAENOTSOCK, WSAEINVAL, WSAEOPNOTSUPP, WSANOTINITIALISED}) {
            EXPECT_TRUE(Detail::IsBrokenListenerError(error)) << error;
        }
        for (const int error : {WSAEMFILE, WSAENOBUFS, WSAECONNRESET, WSAECONNABORTED, WSAENETDOWN}) {
            EXPECT_FALSE(Detail::IsBrokenListenerError(error)) << error;
        }
#else
        for (const int error : {EBADF, EINVAL, ENOTSOCK}) {
            EXPECT_TRUE(Detail::IsBrokenListenerError(error)) << error;
        }
        for (const int error : {EMFILE, ENFILE, ENOBUFS, ENOMEM, ECONNABORTED, ENETDOWN, EPROTO, EHOSTUNREACH}) {
            EXPECT_FALSE(Detail::IsBrokenListenerError(error)) << error;
        }
#endif
    }

#ifndef PLATFORM_WINDOWS
    TEST(SocketTest, ALackOfDescriptorsDoesNotFailTheListener) {
        auto listener = Socket::Listen(0);
        ASSERT_TRUE(listener.has_value());
        auto client = Socket::Connect(listener->GetLocalPort());
        ASSERT_TRUE(client.has_value());

        const int lowestFree = open("/dev/null", O_RDONLY);
        ASSERT_GE(lowestFree, 0);
        close(lowestFree);
        {
            const DescriptorLimit limit(static_cast<rlim_t>(lowestFree));
            ASSERT_TRUE(limit.IsLowered());
            const auto refused = listener->Accept(200ms);
            ASSERT_FALSE(refused.has_value());
            EXPECT_EQ(refused.error(), SocketError::TimedOut);
        }

        // Linux keeps the first client queued through the refused accept(), macOS drops it: the listener takes a later one either way
        client->Close();
        auto later = Socket::Connect(listener->GetLocalPort());
        ASSERT_TRUE(later.has_value());
        ASSERT_TRUE(later->SendAll(AsBytes("x")));
        bool taken = false;
        while (!taken) {
            auto accepted = listener->Accept(kWaitLimit);
            ASSERT_TRUE(accepted.has_value());
            accepted->SetReceiveTimeout(kWaitLimit);
            Array<uint8_t, 1> byte{};
            taken = accepted->Receive(Span<uint8_t>(byte.data(), byte.size())).has_value();  // the closed one only ends
        }
    }
#endif

#ifndef PLATFORM_WINDOWS
    TEST(SocketTest, NoSocketStaysOpenInAStartedProgram) {
        auto listener = Socket::Listen(0);
        ASSERT_TRUE(listener.has_value());
        auto client = Socket::Connect(listener->GetLocalPort());
        ASSERT_TRUE(client.has_value());
        auto accepted = listener->Accept(kWaitLimit);
        ASSERT_TRUE(accepted.has_value());

        const Vector<int> serving = DescriptorsOfPort(listener->GetLocalPort());
        const Vector<int> connecting = DescriptorsOfPort(client->GetLocalPort());
        ASSERT_EQ(serving.size(), 2u);  // the listener and the accepted end
        ASSERT_EQ(connecting.size(), 1u);
        for (const int descriptor : {serving[0], serving[1], connecting[0]}) {
            EXPECT_NE(fcntl(descriptor, F_GETFD) & FD_CLOEXEC, 0) << descriptor;
        }
    }
#endif

    TEST(SocketTest, ConnectToTheLoopbackByPortOnlyStillWorks) {
        auto listener = Socket::Listen(0);
        ASSERT_TRUE(listener.has_value());
        auto client = Socket::Connect(listener->GetLocalPort());
        ASSERT_TRUE(client.has_value());
        EXPECT_TRUE(listener->Accept(kWaitLimit).has_value());
    }

}  // namespace BECore::Tests
