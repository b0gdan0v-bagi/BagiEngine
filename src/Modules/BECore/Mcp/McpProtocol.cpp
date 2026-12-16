#include "McpProtocol.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Utils/EngineVersion.h>

namespace BECore {

    namespace {

        /// The error codes of JSON-RPC 2.0
        namespace RpcError {
            constexpr int kParseError = -32700;
            constexpr int kInvalidRequest = -32600;
            constexpr int kMethodNotFound = -32601;
            constexpr int kInvalidParams = -32602;
        }  // namespace RpcError

        namespace McpMethods {
            constexpr StringView kInitialize = "initialize";
            constexpr StringView kPing = "ping";
            constexpr StringView kListTools = "tools/list";
            constexpr StringView kCallTool = "tools/call";
        }  // namespace McpMethods

        /// The revisions whose `initialize` this server speaks, newest first; a client that asks for another is offered the first
        constexpr Array<StringView, 4> kProtocolVersions = {"2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"};

        constexpr StringView kRpcVersion = "2.0";
        constexpr StringView kDefaultTopic = "start";
        constexpr StringView kImageMember = "png_base64";
        constexpr StringView kTextMember = "text";
        /// The id of the request posted to the control service: the reply goes to its own function, so one does for all
        constexpr int64_t kControlRequestId = 1;

        /// Writes {"id":@p id,"jsonrpc":"2.0",...}; @p id is JSON text
        String MakeResponse(StringView id, FunctionRef<void(JsonWriter&)> writeResult) {
            String text;
            JsonWriter writer(text);
            writer.BeginObject();
            writer.Key("id");
            writer.Raw(id);
            writer.Member("jsonrpc", kRpcVersion);
            writer.Key("result");
            writeResult(writer);
            writer.EndObject();
            return text;
        }

        String MakeError(StringView id, int code, StringView message) {
            String text;
            JsonWriter writer(text);
            writer.BeginObject();
            writer.Key("error");
            writer.BeginObject();
            writer.Member("code", code);
            writer.Member("message", message);
            writer.EndObject();
            writer.Key("id");
            writer.Raw(id);
            writer.Member("jsonrpc", kRpcVersion);
            writer.EndObject();
            return text;
        }

        /// The result of a tool that answers a text; a refusal is one with `isError`, so the model reads it
        String MakeTextResult(StringView id, StringView text, bool isError) {
            return MakeResponse(id, [text, isError](JsonWriter& writer) {
                writer.BeginObject();
                writer.Key("content");
                writer.BeginArray();
                writer.BeginObject();
                writer.Member("text", text);
                writer.Member("type", "text");
                writer.EndObject();
                writer.EndArray();
                if (isError) {
                    writer.Member("isError", true);
                }
                writer.EndObject();
            });
        }

        String MakeImageResult(StringView id, StringView base64) {
            return MakeResponse(id, [base64](JsonWriter& writer) {
                writer.BeginObject();
                writer.Key("content");
                writer.BeginArray();
                writer.BeginObject();
                writer.Member("data", base64);
                writer.Member("mimeType", "image/png");
                writer.Member("type", "image");
                writer.EndObject();
                writer.EndArray();
                writer.EndObject();
            });
        }

        /// What the control service answered, as the result of the tool; @p withScriptGuide puts the table's script guide in front of a `ScriptGuide` text
        String MakeToolResult(const McpTable& table, StringView id, McpToolRun run, bool withScriptGuide, StringView reply) {
            JsonTape tape;
            const bool parsed = tape.Parse(reply).has_value();
            const JsonView root(tape, 0);
            const Optional<bool> ok = parsed ? GetParamBool(root, "ok") : std::nullopt;
            if (!ok) {
                return MakeTextResult(id, "internal_error: the answer of the editor could not be read", true);
            }
            if (!*ok) {
                const Optional<JsonView> error = FindParam(root, "error");
                const JsonView details = error ? *error : JsonView();
                const String code = GetParamString(details, "code").value_or(String());
                String text = Format("{}: {}", code, GetParamString(details, "message").value_or(String()));
                if (const String* hint = table.FindHint(code)) {
                    text.append("\n");
                    text.append(*hint);
                }
                return MakeTextResult(id, text, true);
            }

            const Optional<JsonView> result = FindParam(root, "result");
            const JsonView value = result ? *result : JsonView();
            if (run == McpToolRun::Image) {
                const String base64 = GetParamString(value, kImageMember).value_or(String());
                return base64.empty() ? MakeTextResult(id, "the picture of the editor could not be read", true) : MakeImageResult(id, base64);
            }
            if (run == McpToolRun::ScriptGuide) {
                const Optional<String> text = GetParamString(value, kTextMember);
                if (!text) {
                    return MakeTextResult(id, "the guide of the editor could not be read", true);
                }
                return MakeTextResult(id, withScriptGuide ? "{}\n\n{}"_format(table.GetScriptGuide(), *text) : *text, false);
            }
            return MakeTextResult(id, value.Raw(), false);
        }

        String AnswerGuide(const McpTable& table, StringView id, JsonView arguments) {
            String topic;
            bool hasTopic = false;
            if (const Optional<JsonView> given = FindParam(arguments, "topic"); given && !given->IsNull()) {
                if (!given->ReadText(topic)) {
                    return MakeTextResult(id, "invalid_params: 'topic' is a string", true);
                }
                hasTopic = true;
            }
            String recipe;
            bool hasRecipe = false;
            if (const Optional<JsonView> given = FindParam(arguments, "recipe"); given && !given->IsNull()) {
                if (!given->ReadText(recipe)) {
                    return MakeTextResult(id, "invalid_params: 'recipe' is a string", true);
                }
                hasRecipe = true;
            }
            if (hasRecipe && !hasTopic) {
                return MakeTextResult(id, "invalid_params: 'recipe' needs the 'topic' it belongs to", true);
            }
            if (!hasTopic) {
                topic = kDefaultTopic;
            }
            const String* text = table.FindTopic(topic);
            if (text == nullptr) {
                return MakeTextResult(id, Format("there is no guide topic of this name; the topics are: {}", table.GetTopicNames()), true);
            }
            if (!hasRecipe) {
                return MakeTextResult(id, *text, false);
            }
            if (const McpRecipe* found = table.FindRecipe(topic, recipe)) {
                return MakeTextResult(id, found->text, false);
            }
            String names;
            for (const McpRecipe& entry : table.GetRecipes()) {
                if (StringView(entry.topic) == topic) {
                    names.append(names.empty() ? "" : ", ");
                    names.append(entry.recipe);
                }
            }
            return MakeTextResult(id, Format("the topic '{}' has no recipe of this name; its recipes are: {}", topic, names.empty() ? String("none") : names), true);
        }

        /// The request of the control API a call of @p tool stands for
        String MakeControlRequest(const McpTool& tool, JsonView arguments) {
            String text;
            JsonWriter writer(text);
            writer.BeginObject();
            writer.Member("id", kControlRequestId);
            writer.Member("method", StringView(tool.name));
            writer.Key("params");
            writer.BeginObject();
            String key;
            for (const JsonMember member : arguments.Members()) {
                member.key.ReadText(key);
                // A `null` stands for "not given", which the control methods tell by the absent key; where the schema requires the argument it means something
                if (member.value.IsNull() && std::find(tool.required.begin(), tool.required.end(), key) == tool.required.end()) {
                    continue;
                }
                const auto rename = std::find_if(tool.renames.begin(), tool.renames.end(), [&key](const McpRename& entry) { return entry.argument == key; });
                writer.Key(rename == tool.renames.end() ? StringView(key) : StringView(rename->param));
                writer.Raw(member.value.Raw());
            }
            writer.EndObject();
            writer.EndObject();
            return text;
        }

        void CallTool(const IntrusivePtr<McpTable>& table, StringView id, JsonView params, ControlService& service, const IntrusivePtr<ControlClient>& client, McpReplyFn done, McpCallGuard& guard) {
            const Optional<String> name = GetParamString(params, "name");
            if (!name) {
                done(MakeError(id, RpcError::kInvalidParams, "'name' of the tool is a required string"));
                return;
            }
            const Optional<JsonView> given = FindParam(params, "arguments");
            if (given && !given->IsObject() && !given->IsNull()) {
                done(MakeError(id, RpcError::kInvalidParams, "'arguments' is an object"));
                return;
            }
            // A view that is not valid reads as an object with no member
            const JsonView arguments = given ? *given : JsonView();

            const McpTool* tool = table->FindTool(*name);
            if (tool == nullptr) {
                done(MakeError(id, RpcError::kInvalidParams, "there is no tool of this name; tools/list names them"));
                return;
            }
            if (tool->run == McpToolRun::Guide) {
                done(AnswerGuide(*table, id, arguments));
                return;
            }
            // A `type` that is absent, `null` or empty asks for the index; one that is no string is the method's to refuse
            const bool withScriptGuide = GetParamString(arguments, "type").value_or(String()).empty();
            bool posted = false;
            const auto post = [&] {
                posted = true;
                // The table stays with the reply: the service may answer after the server that asked is gone
                service.Post(
                    MakeControlRequest(*tool, arguments),
                    [table, id = String(id), run = tool->run, withScriptGuide, done = std::move(done)](const String& reply) mutable { done(MakeToolResult(*table, id, run, withScriptGuide, reply)); },
                    client);
            };
            if (guard) {
                guard(*tool, post);
            } else {
                post();
            }
            if (!posted) {
                done(MakeTextResult(id, "the turn of this agent has ended: the call was not run", true));
            }
        }

        String AnswerInitialize(const McpTable& table, StringView id, JsonView params) {
            const Optional<String> requested = GetParamString(params, "protocolVersion");
            if (!requested) {
                return MakeError(id, RpcError::kInvalidParams, "'protocolVersion' is a required string");
            }
            const auto known = std::find(kProtocolVersions.begin(), kProtocolVersions.end(), StringView(*requested));
            const StringView version = known == kProtocolVersions.end() ? kProtocolVersions.front() : *known;
            return MakeResponse(id, [&table, version](JsonWriter& writer) {
                writer.BeginObject();
                writer.Key("capabilities");
                writer.BeginObject();
                writer.Key("tools");
                writer.BeginObject();
                writer.EndObject();
                writer.EndObject();
                writer.Member("instructions", StringView(table.GetInstructions()));
                writer.Member("protocolVersion", version);
                writer.Key("serverInfo");
                writer.BeginObject();
                writer.Member("name", StringView(table.GetServerName()));
                writer.Member("version", kEngineVersion);
                writer.EndObject();
                writer.EndObject();
            });
        }

    }  // namespace

    String MakeMcpTimeoutResponse(StringView message, std::chrono::seconds waited) {
        JsonTape tape;
        const bool parsed = !IsJsonNestedDeeperThan(message, ControlService::kMaxRequestDepth) && tape.Parse(message).has_value();
        const Optional<JsonView> id = parsed ? FindParam(JsonView(tape, 0), "id") : std::nullopt;
        return MakeTextResult(id ? id->Raw() : kNullId, Format("timeout: the editor did not answer in {} s. The call may still run: look at what changed before you repeat it", waited.count()), true);
    }

    void HandleMcpMessage(const IntrusivePtr<McpTable>& table, StringView message, ControlService& service, const IntrusivePtr<ControlClient>& client, McpReplyFn done, McpCallGuard guard) {
        // Before the tape, as the control service does for its requests
        if (IsJsonNestedDeeperThan(message, ControlService::kMaxRequestDepth)) {
            done(MakeError(kNullId, RpcError::kInvalidRequest, "the message is nested too deeply"));
            return;
        }
        JsonTape tape;
        if (const auto parsed = tape.Parse(message); !parsed) {
            done(MakeError(kNullId, RpcError::kParseError, parsed.error().message));
            return;
        }
        const JsonView root(tape, 0);
        if (!root.IsObject()) {
            done(MakeError(kNullId, RpcError::kInvalidRequest, "a message is one JSON object: batches are not served"));
            return;
        }

        const Optional<JsonView> id = FindParam(root, "id");
        if (id && !id->IsString() && !(id->IsInteger() && (id->AsInt64() || id->AsUint64()))) {
            done(MakeError(kNullId, RpcError::kInvalidRequest, "'id' is a string or an integer"));
            return;
        }
        const StringView idText = id ? id->Raw() : kNullId;
        const Optional<String> version = GetParamString(root, "jsonrpc");
        if (!version || StringView(*version) != kRpcVersion) {
            done(MakeError(idText, RpcError::kInvalidRequest, "'jsonrpc' is \"2.0\""));
            return;
        }
        const Optional<String> method = GetParamString(root, "method");
        if (!method) {
            // A response to a request of the server, which makes none, is taken and dropped
            if (FindParam(root, "result") || FindParam(root, "error")) {
                done(std::nullopt);
            } else {
                done(MakeError(idText, RpcError::kInvalidRequest, "'method' is a required string"));
            }
            return;
        }
        if (!id) {
            // A notification asks for nothing to be answered, so nothing is done for it either: a tool call with no answer would be a blind edit
            done(std::nullopt);
            return;
        }

        const Optional<JsonView> given = FindParam(root, "params");
        const JsonView params = given ? *given : JsonView();
        if (given && !given->IsObject()) {
            done(MakeError(idText, RpcError::kInvalidParams, "'params' is an object"));
        } else if (StringView(*method) == McpMethods::kCallTool) {
            CallTool(table, idText, params, service, client, std::move(done), guard);
        } else if (StringView(*method) == McpMethods::kInitialize) {
            done(AnswerInitialize(*table, idText, params));
        } else if (StringView(*method) == McpMethods::kPing) {
            done(MakeResponse(idText, [](JsonWriter& writer) {
                writer.BeginObject();
                writer.EndObject();
            }));
        } else if (StringView(*method) == McpMethods::kListTools) {
            done(MakeResponse(idText, [&table](JsonWriter& writer) { writer.Raw(table->GetToolsListResult()); }));
        } else {
            done(MakeError(idText, RpcError::kMethodNotFound, "this method is not served"));
        }
    }

}  // namespace BECore
