#include "McpServer.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/Utils/AsciiText.h>
#include <random>

namespace BECore {

    namespace {

        constexpr StringView kClientName = "mcp";
        constexpr StringView kHistoryRequest = R"({"id":1,"method":"history","params":{"limit":1}})";
        constexpr StringView kCommitRequest = R"({"id":1,"method":"edit_commit","params":{}})";

        String MakeBeginRequest(StringView label) {
            String text;
            JsonWriter writer(text);
            writer.BeginObject();
            writer.Member("id", 1);
            writer.Member("method", "edit_begin");
            writer.Key("params");
            writer.BeginObject();
            writer.Member("label", label);
            writer.EndObject();
            writer.EndObject();
            return text;
        }

        /// Whether the answer of `history` names an open group
        bool HasOpenGroup(StringView reply) {
            JsonTape tape;
            if (!tape.Parse(reply)) {
                return false;
            }
            const Optional<JsonView> result = FindParam(JsonView(tape, 0), "result");
            const Optional<JsonView> group = result ? FindParam(*result, "group") : std::nullopt;
            return group && !group->IsNull();
        }

        /// A request the server posts for itself, whose answer nobody reads
        void IgnoreReply(const String& /*reply*/) {}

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
          _journal(std::move(settings.journal)),
          _http(std::move(settings.http), HttpLocalPolicy{.acceptsToken = [this](StringView token) { return IsSameSecret(token, _token) || FindIssuedClient(token) || FindTurnClient(token); }},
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
        const auto began = std::chrono::steady_clock::now();
        const StringView token = GetBearerToken(request);
        IntrusivePtr<ControlClient> client = _client;
        String clientName(kClientName.data(), kClientName.size());
        McpCallGuard guard;
        if (!IsSameSecret(token, _token)) {
            client = FindIssuedClient(token, &clientName);
            if (!client) {
                client = FindTurnClient(token, &clientName);
                if (!client) {
                    return MakeErrorResponse({HttpStatus::kUnauthorized, "this token is not valid, or its turn or client has ended"});
                }
                guard = [this, token](const McpTool& tool, FunctionRef<void()> post) { PostInTurn(token, tool, post); };
            }
        }

        const Optional<McpToolCall> toolCall = ReadMcpToolCall(request.body);
        const IntrusivePtr<Call> call = New<Call>();
        HandleMcpMessage(
            _table, request.body, _service, client,
            [gate = _gate, call](Optional<String> response) {
                {
                    const LockGuard lock(gate->mutex);
                    call->response = std::move(response);
                    call->answered = true;
                }
                gate->changed.notify_all();
            },
            std::move(guard));

        UniqueLock<Mutex> lock(_gate->mutex);
        if (Await(lock, *call)) {
            Optional<String> response = std::move(call->response);
            lock.unlock();
            RecordCall(toolCall, clientName, began, response ? ReadMcpOutcome(*response) : McpOutcome{});
            return MakeMcpHttpResponse(std::move(response));
        }
        const bool closing = _gate->stopped;
        lock.unlock();
        if (closing) {
            RecordCall(toolCall, clientName, began, McpOutcome{.ok = false, .text = "the server of the editor is closing"});
            return MakeErrorResponse({HttpStatus::kServiceUnavailable, "the server of the editor is closing"});
        }
        String timeout = MakeMcpTimeoutResponse(request.body, std::chrono::duration_cast<std::chrono::seconds>(_callTimeout));
        RecordCall(toolCall, clientName, began, ReadMcpOutcome(timeout));
        return MakeMcpHttpResponse(std::move(timeout));
    }

    void McpServer::RecordCall(const Optional<McpToolCall>& call, StringView client, std::chrono::steady_clock::time_point began, const McpOutcome& outcome) {
        if (!call) {
            return;
        }
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began);
        _journal.Record(McpCallRecord{.client = client,
                                      .tool = call->name,
                                      .params = call->arguments,
                                      .ok = outcome.ok,
                                      .text = outcome.text,
                                      .durationMs = static_cast<uint32_t>(std::min<int64_t>(elapsed.count(), std::numeric_limits<uint32_t>::max()))});
    }

    bool McpServer::Await(UniqueLock<Mutex>& lock, const Call& call) {
        _gate->changed.wait_for(lock, _callTimeout, [this, &call] { return call.answered || _gate->stopped; });
        return call.answered;
    }

    McpServer::IssuedClient McpServer::IssueClient(StringView prefix) {
        const LockGuard lock(_clientsMutex);
        if (_issued.size() >= kMaxIssuedClients) {
            _issued.erase(_issued.begin());
        }
        IssuedEntry entry;
        entry.name = Format("{}-{}", prefix, ++_lastIssued);
        entry.token = MakeToken();
        entry.client = _service.OpenLocalClient(entry.name);
        IssuedClient issued{entry.name, entry.token};
        _issued.push_back(std::move(entry));
        return issued;
    }

    bool McpServer::RevokeClient(StringView name) {
        const LockGuard lock(_clientsMutex);
        const auto found = std::find_if(_issued.begin(), _issued.end(), [name](const IssuedEntry& entry) { return StringView(entry.name) == name; });
        if (found == _issued.end()) {
            return false;
        }
        _issued.erase(found);
        return true;
    }

    Vector<String> McpServer::GetClientNames() {
        const LockGuard lock(_clientsMutex);
        Vector<String> names;
        names.reserve(_issued.size());
        for (const IssuedEntry& entry : _issued) {
            names.push_back(entry.name);
        }
        return names;
    }

    IntrusivePtr<ControlClient> McpServer::FindIssuedClient(StringView token, String* name) {
        const LockGuard lock(_clientsMutex);
        IntrusivePtr<ControlClient> found;
        for (const IssuedEntry& entry : _issued) {
            if (IsSameSecret(token, entry.token)) {
                found = entry.client;
                if (name != nullptr) {
                    *name = entry.name;
                }
            }
        }
        return found;
    }

    String McpServer::BeginTurn(StringView clientName, String label) {
        const String token = MakeToken();
        const LockGuard lock(_turnMutex);
        CommitTurnGroup();
        _turn = Turn{token, std::move(label), String(clientName.data(), clientName.size()), _service.OpenLocalClient(clientName)};
        return token;
    }

    void McpServer::EndTurn() {
        const LockGuard lock(_turnMutex);
        CommitTurnGroup();
        _turn.reset();
    }

    void McpServer::CommitTurnGroup() {
        if (_turn && std::exchange(_turn->mayHaveGroup, false)) {
            _service.Post(kCommitRequest, &IgnoreReply, _turn->client);
        }
    }

    IntrusivePtr<ControlClient> McpServer::FindTurnClient(StringView token, String* name) {
        const LockGuard lock(_turnMutex);
        if (!_turn || !IsSameSecret(token, _turn->token)) {
            return {};
        }
        if (name != nullptr) {
            *name = _turn->clientName;
        }
        return _turn->client;
    }

    bool McpServer::AskGroupOpen(const IntrusivePtr<ControlClient>& client) {
        const IntrusivePtr<Call> call = New<Call>();
        _service.Post(
            kHistoryRequest,
            [gate = _gate, call](const String& reply) {
                {
                    const LockGuard lock(gate->mutex);
                    call->response = reply;
                    call->answered = true;
                }
                gate->changed.notify_all();
            },
            client);
        UniqueLock<Mutex> lock(_gate->mutex);
        return Await(lock, *call) && HasOpenGroup(*call->response);
    }

    void McpServer::PostInTurn(StringView token, const McpTool& tool, FunctionRef<void()> post) {
        const LockGuard order(_turnOrder);
        bool groupOpen = false;
        if (tool.writes) {
            const IntrusivePtr<ControlClient> client = FindTurnClient(token);
            if (!client) {
                return;
            }
            // Waits for the main thread, so _turnMutex is not held: EndTurn() takes it there
            groupOpen = AskGroupOpen(client);
        }
        // Held over the post: whatever is queued here is queued before the commit of EndTurn()
        const LockGuard lock(_turnMutex);
        if (!_turn || !IsSameSecret(token, _turn->token)) {
            return;
        }
        if (tool.writes && !groupOpen) {
            _service.Post(MakeBeginRequest(_turn->label), &IgnoreReply, _turn->client);
            _turn->mayHaveGroup = true;
        } else if (tool.endsGroup) {
            CommitTurnGroup();
        }
        post();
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

    String MakeMcpSetupText(uint16_t port, StringView token) {
        return Format("export BAGI_MCP_URL=http://127.0.0.1:{}/mcp\n"
                      "export BAGI_MCP_TOKEN={}\n"
                      "claude mcp add --transport http bagi-editor \"$BAGI_MCP_URL\" --header \"Authorization: Bearer $BAGI_MCP_TOKEN\"",
                      port, token);
    }

    String LoadOrCreateMcpToken(StringView file) {
        if (!file.empty()) {
            if (const auto text = ReadTextFile(file)) {
                const StringView kept = AsciiText::TrimBlanks(StringView(*text).substr(0, text->find('\n')));
                if (IsToken(kept)) {
                    if (IsPrivateFile(file)) {
                        return String(kept.data(), kept.size());
                    }
                    LOG_WARNING("MCP: others may read the kept token, so a new one is made and the agents need the new setup line");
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
