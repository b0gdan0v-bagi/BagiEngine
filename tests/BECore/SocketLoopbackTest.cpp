#include <RemoteControl/Socket.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t IPv4(uint8_t first, uint8_t second, uint8_t third, uint8_t fourth) {
            return (static_cast<uint32_t>(first) << 24) | (static_cast<uint32_t>(second) << 16) | (static_cast<uint32_t>(third) << 8) | static_cast<uint32_t>(fourth);
        }

    }  // namespace

    TEST(SocketLoopbackTest, TheLoopbackBlockIsTheWholeOfNet127AndNothingElse) {
        EXPECT_TRUE(Detail::IsLoopbackIPv4(IPv4(127, 0, 0, 1)));
        EXPECT_TRUE(Detail::IsLoopbackIPv4(IPv4(127, 255, 255, 254)));

        EXPECT_FALSE(Detail::IsLoopbackIPv4(IPv4(126, 255, 255, 255)));
        EXPECT_FALSE(Detail::IsLoopbackIPv4(IPv4(128, 0, 0, 0)));
        EXPECT_FALSE(Detail::IsLoopbackIPv4(IPv4(0, 0, 0, 0)));
        EXPECT_FALSE(Detail::IsLoopbackIPv4(IPv4(10, 0, 0, 1)));
        EXPECT_FALSE(Detail::IsLoopbackIPv4(IPv4(192, 168, 0, 1)));
    }

#ifdef PLATFORM_WINDOWS

    // Only here does a full backlog refuse a loopback connect at once; elsewhere the SYN is dropped and the connect waits out
    // its timeout
    TEST(SocketLoopbackTest, ABurstThatNobodyHasAcceptedYetStillGetsIn) {
        constexpr int kBurstSockets = 32;
        auto listener = Socket::Listen(0);
        ASSERT_TRUE(listener.has_value()) << listener.error().c_str();

        Vector<Socket> clients;
        for (int i = 0; i < kBurstSockets; ++i) {
            auto client = Socket::Connect(listener->GetLocalPort());
            ASSERT_TRUE(client.has_value()) << "connect " << i << ": " << client.error().c_str();
            clients.push_back(std::move(*client));
        }
    }

#endif  // PLATFORM_WINDOWS

}  // namespace BECore::Tests
