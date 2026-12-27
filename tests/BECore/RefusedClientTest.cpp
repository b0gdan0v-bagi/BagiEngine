#include <BECore/WebSocketTestClient.h>
#include <Common/Printers.h>
#include <RemoteControl/WebSocketListener.h>
#include <gtest/gtest.h>
#include <thread>

namespace BECore::Tests {

    using namespace std::chrono_literals;

    // A request that reaches a closed socket is answered with a reset, and a reset destroys the 503 the client has not read (Socket.h)
    TEST(RefusedClientTest, AClientThatSendsItsRequestLateStillReadsWhyItWasRefused) {
        WebSocketListenerSettings settings;
        settings.maxConnections = 0;
        WebSocketListener listener(std::move(settings), WebSocketHandler{});
        const auto port = listener.Start(0);
        ASSERT_TRUE(port.has_value());

        auto client = WebSocketTestClient::Open(*port);
        ASSERT_TRUE(client.has_value());
        const String request = HandshakeRequest(*port);
        const size_t half = request.size() / 2;

        std::this_thread::sleep_for(300ms);  // the slow client itself, not a wait for the server
        EXPECT_TRUE(client->TrySend(AsBytes(request.substr(0, half))));
        std::this_thread::sleep_for(100ms);  // lets a reset of the first half arrive
        EXPECT_TRUE(client->TrySend(AsBytes(request.substr(half))));

        const String answer = client->ReadHttpResponse();
        EXPECT_TRUE(StringView(answer).starts_with("HTTP/1.1 503 Service Unavailable\r\n")) << answer;
        EXPECT_TRUE(client->WaitForEndOfStream());
    }

}  // namespace BECore::Tests
