#pragma once

// A raw HTTP client of the tests of the local HTTP server and of what is built on it: a request as text in, the bytes of the answer out.

#include <BECore/Format/Format.h>
#include <Common/Wait.h>
#include <RemoteControl/Socket.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// A `POST /mcp` that the local policy admits when the server takes @p token
    inline String MakeMcpPost(StringView body, StringView token) {
        return Format("POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer {}\r\nContent-Length: {}\r\n\r\n{}", token, body.size(), body);
    }

    inline Span<const uint8_t> BytesOfText(StringView text) {
        return Span<const uint8_t>(reinterpret_cast<const uint8_t*>(text.data()), text.size());
    }

    /// A socket to @p port of the loopback whose reads give up after kWaitLimit
    inline Socket ConnectLocal(uint16_t port) {
        auto socket = Socket::Connect(port);
        EXPECT_TRUE(socket.has_value()) << (socket ? "" : socket.error().c_str());
        if (!socket) {
            return {};
        }
        socket->SetReceiveTimeout(kWaitLimit);
        return std::move(*socket);
    }

    /// What the server sends until it ends the connection
    inline String ReadToEnd(Socket& socket) {
        String text;
        Array<uint8_t, 4096> chunk;
        while (const auto received = socket.Receive(Span<uint8_t>(chunk.data(), chunk.size()))) {
            text.append(reinterpret_cast<const char*>(chunk.data()), *received);
        }
        return text;
    }

    inline bool HasHttpStatus(const String& response, int status) {
        return StringView(response).starts_with(Format("HTTP/1.1 {} ", status));
    }

}  // namespace BECore::Tests
