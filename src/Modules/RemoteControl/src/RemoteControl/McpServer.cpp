#include "McpServer.h"

#include <BECore/Control/ControlService.h>
#include <BECore/File/File.h>
#include <BECore/Mcp/McpProtocol.h>
#include <BECore/Utils/AsciiText.h>
#include <random>

namespace BECore {

    namespace {

        constexpr StringView kClientName = "mcp";

        /// 256 bits from the system's generator
        constexpr size_t kTokenWords = 8;
        constexpr size_t kTokenLength = kTokenWords * 2 * sizeof(uint32_t);

        String MakeToken() {
            std::random_device random;
            String token;
            for (size_t i = 0; i < kTokenWords; ++i) {
                token += Format("{:08x}", static_cast<uint32_t>(random()));
            }
            return token;
        }

        bool IsToken(StringView text) {
            return text.size() == kTokenLength && std::all_of(text.begin(), text.end(), [](char letter) { return AsciiText::IsDigit(letter) || (letter >= 'a' && letter <= 'f'); });
        }

    }  // namespace

    McpServer::McpServer(ControlService& service, IntrusivePtr<McpTable> table, McpServerSettings settings)
        : _service(service), _table(std::move(table)), _token(std::move(settings.token)), _callTimeout(settings.callTimeout), _client(service.OpenLocalClient(kClientName)), _gate(New<Gate>()),
          _http(std::move(settings.http), HttpLocalPolicy{.acceptsToken = [this](StringView token) { return IsSameSecret(token, _token); }},
                HttpServerHandler{.answer = [this](const HttpRequest& request) { return Answer(request); }, .wake = [this] { Wake(); }}) {}

    McpServer::~McpServer() {
        Stop();
    }

    std::expected<uint16_t, ControlError> McpServer::Start(uint16_t port) {
        if (!IsRunning()) {
            // No thread of the server runs, so the flag of the last Stop() can go
            const LockGuard lock(_gate->mutex);
            _gate->stopped = false;
        }
        return _http.Start(port);
    }

    void McpServer::Wake() {
        {
            const LockGuard lock(_gate->mutex);
            _gate->stopped = true;
        }
        _gate->changed.notify_all();
    }

    HttpResponse McpServer::Answer(const HttpRequest& request) {
        const IntrusivePtr<Call> call = New<Call>();
        HandleMcpMessage(_table, request.body, _service, _client, [gate = _gate, call](Optional<String> response) {
            {
                const LockGuard lock(gate->mutex);
                call->response = std::move(response);
                call->answered = true;
            }
            gate->changed.notify_all();
        });

        UniqueLock lock(_gate->mutex);
        _gate->changed.wait_for(lock, _callTimeout, [this, &call] { return call->answered || _gate->stopped; });
        if (call->answered) {
            return MakeMcpHttpResponse(std::move(call->response));
        }
        if (_gate->stopped) {
            return MakeErrorResponse({HttpStatus::kServiceUnavailable, "the server of the editor is closing"});
        }
        return MakeMcpHttpResponse(MakeMcpTimeoutResponse(request.body, std::chrono::duration_cast<std::chrono::seconds>(_callTimeout)));
    }

    HttpResponse MakeMcpHttpResponse(Optional<String> message) {
        if (!message) {
            return HttpResponse{.status = HttpStatus::kAccepted};
        }
        HttpResponse response;
        response.headers.push_back({"Content-Type", "application/json"});
        response.body = std::move(*message);
        return response;
    }

    String LoadOrCreateMcpToken(StringView file) {
        if (!file.empty()) {
            if (const auto text = ReadTextFile(file)) {
                const StringView kept = AsciiText::TrimBlanks(StringView(*text).substr(0, text->find('\n')));
                if (IsToken(kept)) {
                    return String(kept.data(), kept.size());
                }
            }
        }
        String token = MakeToken();
        if (file.empty()) {
            LOG_WARNING("MCP: there is no folder to keep the token in: a setup line works until the program ends");
        } else if (const auto written = WritePrivateFile(file, token); !written) {
            LOG_WARNING("MCP: the token cannot be kept, so a setup line works until the program ends: {}", written.error());
        }
        return token;
    }

}  // namespace BECore
