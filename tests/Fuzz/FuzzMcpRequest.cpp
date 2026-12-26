#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Mcp/McpProtocol.h>
#include <BECore/Mcp/McpTable.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlStructure.h>
#include <BECore/Scene/SceneControlUndo.h>
#include <BECore/Scene/SceneManager.h>
#include <Fuzz/FuzzTargets.h>
#include <RemoteControl/HttpRequest.h>
#include <RemoteControl/McpServer.h>
#include <RemoteControl/PageServer.h>

namespace BECore::Fuzz {

    namespace {

        /// The token the server of the target takes; the seeds of whole requests carry it as it is
        constexpr StringView kToken = "5eed0000000000000000000000000000000000000000000000000000000070ce";
        /// Frames the target lets a deferred call wait for its answer; the rest is answered by Shutdown()
        constexpr int kFramesToWait = 4;

        /// Tools over the methods the target registers, one of every way a tool runs
        constexpr StringView kTable = R"({"server":"fuzz","instructions":"i","tools":[
{"name":"scene_tree","description":"d","inputSchema":{"type":"object"},"run":"call","renames":{},"writes":false,"endsGroup":false},
{"name":"scene_set","description":"d","inputSchema":{"type":"object","properties":{"node":{},"value":{}},"required":["node","value"]},"run":"call","renames":{},"writes":true,"endsGroup":false},
{"name":"scene_add_node","description":"d","inputSchema":{"type":"object","properties":{"name":{},"parent":{},"index":{}},"required":["name"]},"run":"call","renames":{},"writes":true,"endsGroup":false},
{"name":"scene_move_node","description":"d","inputSchema":{"type":"object","properties":{"node":{},"parent":{}},"required":["node","parent"]},"run":"call","renames":{},"writes":true,"endsGroup":false},
{"name":"undo","description":"d","inputSchema":{"type":"object"},"run":"call","renames":{},"writes":true,"endsGroup":true},
{"name":"viewport_screenshot","description":"d","inputSchema":{"type":"object","properties":{"max_size":{}}},"run":"image","renames":{"max_size":"maxSize"},"writes":false,"endsGroup":false},
{"name":"guide","description":"d","inputSchema":{"type":"object","properties":{"topic":{},"recipe":{}}},"run":"guide","renames":{},"writes":false,"endsGroup":false}],
"guide":{"start":"read the tree first"},"scriptGuide":"how a script runs","hints":{"node_not_found":"read the tree again"},"deniedBuiltIns":["Bash"]})";

        constexpr const char* kScene = R"(<SceneManager><scenes><scene type="Scene" name="Fuzz"><nodes>
  <node name="Board"><components><component type="TransformComponent" x="1" y="2"/></components><children>
    <node name="Cell"><components><component type="RectComponent" width="3" height="4"/></components></node>
  </children></node>
</nodes></scene></scenes></SceneManager>)";

        IntrusivePtr<SceneManager> MakeScene() {
            XmlDeserializer deserializer;
            FUZZ_CHECK(deserializer.LoadFromString(kScene));
            IntrusivePtr<SceneManager> manager = New<SceneManager>();
            manager->Deserialize(deserializer);
            manager->Initialize();
            return manager;
        }

        /// The request a client that knows the token sends with @p body
        String PostOf(StringView body) {
            return Format("POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer {}\r\nContent-Length: {}\r\n\r\n{}", kToken, body.size(), body);
        }

        void CheckMessage(StringView json) {
            JsonTape tape;
            FUZZ_CHECK(tape.Parse(json).has_value());
            const JsonView message(tape, 0);
            FUZZ_CHECK(message.IsObject() && GetParamString(message, "jsonrpc") == Optional<String>(String("2.0")));
            FUZZ_CHECK(FindParam(message, "id").has_value());
            FUZZ_CHECK(FindParam(message, "result").has_value() != FindParam(message, "error").has_value());
        }

        /// The bytes that go back to the client: an HTTP answer whose length holds, a JSON-RPC message when it is 200
        void CheckAnswer(const HttpResponse& response, bool mayEchoToken) {
            const String bytes = BuildHttpResponse(response);
            const StringView text = bytes;
            FUZZ_CHECK(text.starts_with(Format("HTTP/1.1 {} ", response.status)));
            const size_t headEnd = text.find("\r\n\r\n");
            FUZZ_CHECK(headEnd != StringView::npos);
            const StringView body = text.substr(headEnd + 4);
            FUZZ_CHECK(text.substr(0, headEnd + 2).find(Format("\r\nContent-Length: {}\r\n", body.size())) != StringView::npos);
            if (response.status == HttpStatus::kOk) {
                CheckMessage(body);
            }
            FUZZ_CHECK(response.status != HttpStatus::kAccepted || body.empty());
            FUZZ_CHECK(mayEchoToken || text.find(kToken) == StringView::npos);
        }

        /// The same bytes as a browser's request to the page server, which shares the reader and admits without a token
        void CheckPageRequest(StringView request) {
            const HttpLocalPolicy policy{.kind = HttpPolicyKind::Pages};
            HttpRequestReader reader(policy);
            const HttpReadState state = reader.Feed(Span<const uint8_t>(reinterpret_cast<const uint8_t*>(request.data()), request.size()));
            if (state == HttpReadState::Refused) {
                CheckAnswer(MakeErrorResponse(reader.GetError()), false);
                return;
            }
            if (state != HttpReadState::Complete) {
                return;
            }
            const HttpRequest& admitted = reader.GetRequest();
            FUZZ_CHECK(admitted.method == "GET" || admitted.method == "HEAD");
            FUZZ_CHECK(admitted.body.empty());
            const String* origin = admitted.FindHeader("origin");
            FUZZ_CHECK(origin == nullptr || IsLoopbackOrigin(*origin));
            if (const Optional<String> path = PagePathOfTarget(admitted.target)) {
                // No name of the path leads up or out, however the target spelled it
                const String framed = Format("/{}/", *path);
                FUZZ_CHECK(framed.find("//") == String::npos && framed.find("/../") == String::npos && framed.find("/./") == String::npos);
                FUZZ_CHECK(path->find('\\') == String::npos && path->find('\0') == String::npos);
            }
        }

    }  // namespace

    void FuzzMcpRequest(const uint8_t* data, size_t size) {
        // An input that opens an object is the body of an admitted request, so mutations of it reach the protocol; any other is the whole request
        const StringView input(reinterpret_cast<const char*>(data), size);
        const String request = input.starts_with("{") ? PostOf(input) : String(input.data(), input.size());
        CheckPageRequest(request);

        const HttpLocalPolicy policy{.acceptsToken = [](StringView token) { return IsSameSecret(token, kToken); }};
        HttpRequestReader reader(policy);
        const HttpReadState state = reader.Feed(Span<const uint8_t>(reinterpret_cast<const uint8_t*>(request.data()), request.size()));

        auto table = McpTable::Parse(kTable);
        FUZZ_CHECK(table.has_value());

        IntrusivePtr<SceneManager> scenes;  // before the service: its handlers ask for it. Made on the first request that does
        SceneEditHistory history;           // before the service too, for the same reason
        ControlService service;
        RegisterControlBuiltins(service);  // holds methods the table does not name
        const auto activeScene = [&scenes] {
            if (!scenes) {
                scenes = MakeScene();
            }
            return scenes->GetActiveScene();
        };
        // Never authoring: a request must not grow the pool
        RegisterSceneControl(service, activeScene, {}, &history);
        RegisterSceneStructureControl(service, activeScene, [] { return false; }, history);
        RegisterSceneUndoControl(service, activeScene, history);
        service.RegisterHandler("viewport_screenshot", [](ControlCall& call) {
            call.Reply([](JsonWriter& writer) {
                writer.BeginObject();
                writer.Member("height", 1);
                writer.Member("png_base64", "AAAA");
                writer.Member("width", 1);
                writer.EndObject();
            });
        });
        service.SetCallGate("mcp-fuzz", [&table, state](const ControlCall& call) -> Optional<ControlError> {
            FUZZ_CHECK(state == HttpReadState::Complete);
            FUZZ_CHECK((*table)->FindTool(call.GetMethod()) != nullptr);
            return std::nullopt;
        });
        const IntrusivePtr<ControlClient> client = service.OpenLocalClient("mcp");

        if (state != HttpReadState::Complete) {
            if (state == HttpReadState::Refused) {
                CheckAnswer(MakeErrorResponse(reader.GetError()), false);
            }
            FUZZ_CHECK(!service.HasQueuedRequests());
            return;
        }

        const HttpRequest& admitted = reader.GetRequest();
        FUZZ_CHECK(GetBearerToken(admitted) == kToken);
        // The protocol repeats what the client wrote (an id, a name), so a body that holds the token, plainly or escaped, may get it back
        const bool mayEchoToken = admitted.body.find(kToken.data(), 0, kToken.size()) != String::npos || admitted.body.find('\\') != String::npos;

        int answers = 0;
        Optional<String> answer;
        HandleMcpMessage(*table, admitted.body, service, client, [&answers, &answer](Optional<String> response) {
            ++answers;
            answer = std::move(response);
        });
        service.Drain();
        for (int frame = 0; frame < kFramesToWait && answers == 0; ++frame) {
            service.EndFrame();
        }
        service.Shutdown();  // answers what is still deferred

        FUZZ_CHECK(answers == 1);
        CheckAnswer(MakeMcpHttpResponse(std::move(answer)), mayEchoToken);
        CheckMessage(MakeMcpTimeoutResponse(admitted.body, std::chrono::seconds(1)));
    }

}  // namespace BECore::Fuzz
