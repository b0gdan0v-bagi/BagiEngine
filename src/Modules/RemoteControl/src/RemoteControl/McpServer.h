#pragma once

#include <BECore/Control/ControlClient.h>
#include <BECore/Control/ControlTypes.h>
#include <BECore/Mcp/McpTable.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Threading/ConditionVariable.h>
#include <BECore/Threading/Mutex.h>
#include <BECore/Types/Types.h>
#include <RemoteControl/HttpServer.h>
#include <chrono>
#include <cstdint>
#include <expected>

namespace BECore {

    class ControlService;

    struct McpServerSettings {
        /// Who may post: the holder of this bearer token. Empty admits nobody
        String token;

        /// How long a call waits for the editor before it is answered with a refusal; the call itself stays queued
        std::chrono::milliseconds callTimeout{120'000};

        HttpServerSettings http{.logName = "MCP", .threadName = "MCP"};
    };

    /**
     * @brief The editor's MCP server: `POST /mcp` on 127.0.0.1 (HttpServer), each message taken by HandleMcpMessage() over the control service.
     *
     * Its calls are those of the local client `mcp`, so the Activity panel and the edit history name it, and they run in the order they
     * arrive. A connection's thread waits for the main thread's answer, so the main loop has to run (a request wakes it) and Stop() has to
     * come before ControlService::Shutdown().
     */
    class McpServer {
    public:
        McpServer(ControlService& service, IntrusivePtr<McpTable> table, McpServerSettings settings);
        ~McpServer();

        McpServer(const McpServer&) = delete;
        McpServer& operator=(const McpServer&) = delete;

        /// Starts listening on @p port (0 picks a free one) and returns the port in use. The error is a message for the log
        [[nodiscard]] std::expected<uint16_t, ControlError> Start(uint16_t port);

        /// Ends the waits of the calls under way and joins every thread; a queued call still runs or is answered by the control service. Safe to call twice
        void Stop() {
            _http.Stop();
        }

        [[nodiscard]] bool IsRunning() const {
            return _http.IsRunning();
        }

        /// 0 when the server is not running
        [[nodiscard]] uint16_t GetPort() const {
            return _http.GetPort();
        }

    private:
        /// What a connection waits on. Counted, because a queued call answers after its wait has ended, and after the server is gone too
        struct Gate : RefCountedAtomic {
            Mutex mutex{BE_LOCK_SITE("MCP answers")};
            ConditionVariable changed;
            bool stopped = false;  // guarded by mutex
        };

        /// The answer of one message; both fields are guarded by the gate's mutex
        struct Call : RefCountedAtomic {
            bool answered = false;
            Optional<String> response;
        };

        [[nodiscard]] HttpResponse Answer(const HttpRequest& request);

        /// Ends the waits, those that begin later too
        void Wake();

        ControlService& _service;
        const IntrusivePtr<McpTable> _table;
        const String _token;
        const std::chrono::milliseconds _callTimeout;
        const IntrusivePtr<ControlClient> _client;
        IntrusivePtr<Gate> _gate;
        HttpServer _http;  // the last member: its threads call into the others
    };

    /// The HTTP answer for what the protocol said to one message: 200 with its JSON, 202 with no body for a message that gets none
    [[nodiscard]] HttpResponse MakeMcpHttpResponse(Optional<String> message);

    /**
     * @brief The token kept in @p file, or a new one that is written there for this user alone.
     *
     * It outlives the program, so the setup line a person gave their agent keeps working. An empty @p file, or one that cannot be written, gives a
     * token of this run only, with a warning. The token is never logged.
     */
    [[nodiscard]] String LoadOrCreateMcpToken(StringView file);

}  // namespace BECore
