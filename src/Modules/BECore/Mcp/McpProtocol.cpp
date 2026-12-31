#include "McpProtocol.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Mcp/McpAppCard.h>
#include <BECore/Mcp/McpHowtoLive.h>
#include <BECore/Text/Utf8.h>
#include <BECore/Utils/AsciiText.h>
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
            constexpr StringView kListPrompts = "prompts/list";
            constexpr StringView kGetPrompt = "prompts/get";
        }  // namespace McpMethods

        /// The revisions whose `initialize` this server speaks, newest first; a client that asks for another is offered the first
        constexpr Array<StringView, 4> kProtocolVersions = {"2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"};

        constexpr StringView kRpcVersion = "2.0";
        constexpr StringView kDefaultTopic = "start";
        constexpr StringView kImageMember = "png_base64";
        constexpr StringView kNoteMember = "note";
        constexpr StringView kTextMember = "text";
        constexpr StringView kQueryMember = "query";
        constexpr StringView kNextMember = "next";
        /// The id of the request posted to the control service: the reply goes to its own function, so one does for all
        constexpr int64_t kControlRequestId = 1;
        /// The longest request a client may put in a prompt: it is a person's sentence, and it is sent back whole in the message
        constexpr size_t kPromptRequestMaxBytes = 2000;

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

        /// The picture, then @p note as a text content when it is not empty
        String MakeImageResult(StringView id, StringView base64, StringView note) {
            return MakeResponse(id, [base64, note](JsonWriter& writer) {
                writer.BeginObject();
                writer.Key("content");
                writer.BeginArray();
                writer.BeginObject();
                writer.Member("data", base64);
                writer.Member("mimeType", "image/png");
                writer.Member("type", "image");
                writer.EndObject();
                if (!note.empty()) {
                    writer.BeginObject();
                    writer.Member("text", note);
                    writer.Member("type", "text");
                    writer.EndObject();
                }
                writer.EndArray();
                writer.EndObject();
            });
        }

        /// Whether the row's `next` goes into the answer @p value: only into an object that has no `next` of its own, and, for a row with `nextWhen`, that has the member
        bool WantsNext(const McpTool& tool, JsonView value) {
            if (tool.next.empty() || !value.IsObject() || value.Find(kNextMember)) {
                return false;
            }
            if (tool.nextWhen.empty()) {
                return true;
            }
            const Optional<JsonView> when = value.Find(tool.nextWhen);
            return when && !when->IsNull() && when->AsBool() != false;
        }

        /// The members of @p object as they are, then `next`
        String AddNext(JsonView object, const String& next) {
            String text;
            JsonWriter writer(text);
            writer.BeginObject();
            String key;
            for (const JsonMember member : object.Members()) {
                member.key.ReadText(key);
                writer.Key(StringView(key));
                writer.Raw(member.value.Raw());
            }
            writer.Member(kNextMember, StringView(next));
            writer.EndObject();
            return text;
        }

        /// What the control service answered, as the result of the tool; @p withScriptGuide puts the table's script guide in front of a `ScriptGuide` text
        String MakeToolResult(const McpTable& table, StringView id, const McpTool& tool, bool withScriptGuide, StringView reply) {
            const McpToolRun run = tool.run;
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
                if (base64.empty()) {
                    return MakeTextResult(id, "the picture of the editor could not be read", true);
                }
                return MakeImageResult(id, base64, GetParamString(value, kNoteMember).value_or(String()));
            }
            if (run == McpToolRun::ScriptGuide) {
                const Optional<String> text = GetParamString(value, kTextMember);
                if (!text) {
                    return MakeTextResult(id, "the guide of the editor could not be read", true);
                }
                return MakeTextResult(id, withScriptGuide ? "{}\n\n{}"_format(table.GetScriptGuide(), *text) : *text, false);
            }
            if (run == McpToolRun::Call && WantsNext(tool, value)) {
                return MakeTextResult(id, AddNext(value, tool.next), false);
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
                // The exported schema defaults 'recipe' to "": empty is the whole topic, as for null
                hasRecipe = !recipe.empty();
            }
            if (hasRecipe && !hasTopic) {
                return MakeTextResult(id, "invalid_params: 'recipe' needs the 'topic' it belongs to", true);
            }
            if (!hasTopic) {
                topic = kDefaultTopic;
            }
            const String* text = table.FindTopic(topic);
            if (text == nullptr) {
                return MakeTextResult(id, Format("there is no guide topic of this name; the topics are: {}, {}", table.GetTopicNames(), kMcpAppTopic), true);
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

        /// The scoring rule of `howto` is written twice, here and in `bagi_guide.howto` (tools/control/CLAUDE.md, "The editor's own MCP server"): change both
        constexpr size_t kHowtoMaxHits = 5;
        constexpr size_t kHowtoMaxWords = 8;
        constexpr size_t kHowtoMinWordBytes = 3;
        constexpr size_t kHowtoSnippetBytes = 160;
        constexpr int kScoreInTitle = 3;
        constexpr int kScoreInKeyword = 2;
        constexpr int kScoreInText = 1;

        bool IsWordByte(char c) {
            return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        }

        /// The words of @p query that `howto` looks for: lower case, of at least `kHowtoMinWordBytes`, each once, the first `kHowtoMaxWords`
        Vector<String> QueryWords(StringView query) {
            Vector<String> words;
            String word;
            const auto close = [&] {
                const bool known = std::find(words.begin(), words.end(), word) != words.end();
                if (word.size() >= kHowtoMinWordBytes && !known && words.size() < kHowtoMaxWords) {
                    words.push_back(word);
                }
                word.clear();
            };
            for (const char c : query) {
                const char lower = AsciiText::ToLower(c);
                if (IsWordByte(lower)) {
                    word.push_back(lower);
                } else {
                    close();
                }
            }
            close();
            return words;
        }

        /// Per word the best of title, keyword and text, summed over the words
        int ScoreRecipe(const McpRecipe& recipe, const Vector<String>& words) {
            int score = 0;
            for (const String& word : words) {
                int best = AsciiText::ContainsIgnoreCase(recipe.text, word) ? kScoreInText : 0;
                for (const String& keyword : recipe.keywords) {
                    if (AsciiText::ContainsIgnoreCase(keyword, word)) {
                        best = std::max(best, kScoreInKeyword);
                        break;
                    }
                }
                if (AsciiText::ContainsIgnoreCase(recipe.title, word)) {
                    best = kScoreInTitle;
                }
                score += best;
            }
            return score;
        }

        /// The first line of the body (after the heading) that holds something, at most `kHowtoSnippetBytes` long and cut at a character boundary
        StringView SnippetOf(const McpRecipe& recipe) {
            StringView rest(recipe.text);
            const size_t headingEnd = rest.find('\n');
            rest = headingEnd == StringView::npos ? StringView() : rest.substr(headingEnd + 1);
            while (!rest.empty()) {
                const size_t lineEnd = rest.find('\n');
                StringView line = rest.substr(0, lineEnd);
                rest = lineEnd == StringView::npos ? StringView() : rest.substr(lineEnd + 1);
                const bool blank = std::all_of(line.begin(), line.end(), [](char c) { return c == ' ' || c == '\t' || c == '\r'; });
                if (blank) {
                    continue;
                }
                return Utf8::CutToBytes(line, kHowtoSnippetBytes);
            }
            return {};
        }

        /// The words of the query of a `howto` call, or in @p refusal the result that refuses it
        Vector<String> ReadHowtoWords(StringView id, JsonView arguments, String& refusal) {
            String query;
            const Optional<JsonView> given = FindParam(arguments, kQueryMember);
            if (!given || !given->ReadText(query)) {
                refusal = MakeTextResult(id, "invalid_params: 'query' is a required string, the words of what you want to do", true);
                return {};
            }
            Vector<String> words = QueryWords(query);
            if (words.empty()) {
                refusal = MakeTextResult(id, "invalid_params: 'query' needs a word of at least 3 letters or digits, such as \"move a node\"", true);
            }
            return words;
        }

        /// The recipes `howto` answers for a query: the table's indexes of the best, and the number of recipes that scored
        struct HowtoHits {
            Vector<size_t> best;
            size_t total = 0;
        };

        HowtoHits FindHowtoHits(const McpTable& table, const Vector<String>& words) {
            const Vector<McpRecipe>& recipes = table.GetRecipes();
            Vector<int> scores;
            HowtoHits hits;
            for (const McpRecipe& recipe : recipes) {
                scores.push_back(ScoreRecipe(recipe, words));
                hits.total += scores.back() > 0 ? 1 : 0;
            }
            while (hits.best.size() < std::min(hits.total, kHowtoMaxHits)) {
                // The first of equal scores wins, which keeps the order of the table
                size_t best = 0;
                for (size_t index = 1; index < scores.size(); ++index) {
                    if (scores[index] > scores[best]) {
                        best = index;
                    }
                }
                scores[best] = 0;
                hits.best.push_back(best);
            }
            return hits;
        }

        /// The answer of `howto`: the guide's hits and, when the editor was asked and found something, its commands and types. `hint` and `topics` only when nothing was found anywhere
        String AnswerHowto(const McpTable& table, StringView id, const HowtoHits& hits, const McpHowtoLive& live) {
            const bool foundNothing = hits.total == 0 && live.commands.empty() && live.types.empty();
            String text;
            JsonWriter writer(text);
            writer.BeginObject();
            if (!live.commands.empty()) {
                writer.Key("commands");
                writer.BeginArray();
                for (const McpHowtoCommand& command : live.commands) {
                    writer.BeginObject();
                    writer.Member("id", StringView(command.id));
                    writer.Member("label", StringView(command.label));
                    writer.Member("read", StringView(command.read));
                    writer.EndObject();
                }
                writer.EndArray();
            }
            if (foundNothing) {
                writer.Member("hint", "nothing matches: try other words, or guide() lists the topics");
            }
            writer.Key("hits");
            writer.BeginArray();
            for (const size_t index : hits.best) {
                const McpRecipe& hit = table.GetRecipes()[index];
                writer.BeginObject();
                writer.Member("read", Format("guide(topic=\"{}\", recipe=\"{}\")", hit.topic, hit.recipe));
                writer.Member("recipe", StringView(hit.recipe));
                writer.Member("snippet", SnippetOf(hit));
                writer.Member("title", StringView(hit.title));
                writer.Member("topic", StringView(hit.topic));
                writer.EndObject();
            }
            writer.EndArray();
            if (foundNothing) {
                writer.Key("topics");
                writer.BeginArray();
                for (const String& topic : table.GetTopics()) {
                    writer.Value(StringView(topic));
                }
                writer.EndArray();
            }
            writer.Member("total", static_cast<int64_t>(hits.total));
            if (!live.types.empty()) {
                writer.Key("types");
                writer.BeginArray();
                for (const McpHowtoType& type : live.types) {
                    writer.BeginObject();
                    if (!type.field.empty()) {
                        writer.Member("field", StringView(type.field));
                    }
                    writer.Member("match", StringView(type.match));
                    writer.Member("name", StringView(type.name));
                    writer.Member("read", StringView(type.read));
                    writer.EndObject();
                }
                writer.EndArray();
            }
            writer.EndObject();
            return MakeTextResult(id, text, false);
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
            for (const McpDefault& entry : tool.defaults) {
                const Optional<JsonView> held = arguments.Find(entry.param);
                if (!held || held->IsNull()) {
                    writer.Member(entry.param, StringView(entry.text));
                }
            }
            writer.EndObject();
            writer.EndObject();
            return text;
        }

        /**
         * @brief Asks the editor for the part of an answer that the table has not, as a call of @p tool
         *
         * @p answer is called once, with the reply or, when the guard does not run the post, with an empty text at once: the call never depends
         * on the editor.
         */
        void PostLivePart(const McpTool& tool, String request, ControlService& service, const IntrusivePtr<ControlClient>& client, McpCallGuard& guard,
                          MoveOnlyFunction<void(StringView reply)> answer) {
            bool posted = false;
            const auto post = [&] {
                posted = true;
                service.Post(request, [answer = std::move(answer)](const String& reply) mutable { answer(reply); }, client);
            };
            if (guard) {
                guard(tool, post);
            } else {
                post();
            }
            if (!posted) {
                answer(StringView());
            }
        }

        /// `howto`: the guide's hits from the table, and what the editor says of the words. A guard that refuses the post, a service that is shut down,
        /// a Play run with no `editor_commands` or an unreadable reply give the guide's answer alone
        void CallHowto(const IntrusivePtr<McpTable>& table, StringView id, JsonView arguments, const McpTool& tool, ControlService& service, const IntrusivePtr<ControlClient>& client, McpReplyFn done,
                       McpCallGuard& guard) {
            String refusal;
            Vector<String> words = ReadHowtoWords(id, arguments, refusal);
            if (!refusal.empty()) {
                done(std::move(refusal));
                return;
            }
            HowtoHits hits = FindHowtoHits(*table, words);
            String request = MakeHowtoLiveRequest(words);
            // The table stays with the reply, as for any tool: the service may answer after the server that asked is gone
            PostLivePart(tool, std::move(request), service, client, guard,
                         [table, id = String(id), words = std::move(words), hits = std::move(hits), done = std::move(done)](StringView reply) mutable {
                             done(AnswerHowto(*table, id, hits, ReadHowtoLive(reply, words)));
                         });
        }

        /// `guide("app")`: the card of the program, whose documents and panels the editor is asked for
        void CallAppCard(const IntrusivePtr<McpTable>& table, StringView id, JsonView arguments, const McpTool& tool, ControlService& service, const IntrusivePtr<ControlClient>& client,
                         McpReplyFn done, McpCallGuard& guard) {
            // As AnswerGuide: `null` and empty are no recipe
            String recipe;
            if (const Optional<JsonView> given = FindParam(arguments, "recipe"); given && !given->IsNull() && (!given->ReadText(recipe) || !recipe.empty())) {
                done(MakeTextResult(id, Format("invalid_params: the topic '{}' has no recipes; leave 'recipe' out", kMcpAppTopic), true));
                return;
            }
            PostLivePart(tool, MakeAppCardRequest(), service, client, guard, [table, id = String(id), done = std::move(done)](StringView reply) mutable {
                done(MakeTextResult(id, MakeAppCardText(table->GetAppIdentity(), reply, table->GetAppTopics(), table->GetAppGuideError()), false));
            });
        }

        /// The refusal of the first member of @p arguments that the schema of @p tool lacks; empty when every member is known. It names what the tool takes, so the model can mend the call
        String RefuseUnknownArgument(StringView id, const McpTool& tool, JsonView arguments) {
            String key;
            for (const JsonMember member : arguments.Members()) {
                member.key.ReadText(key);
                if (std::find(tool.arguments.begin(), tool.arguments.end(), key) != tool.arguments.end()) {
                    continue;
                }
                const String takes = StringUtils::Join(tool.arguments, ", ");
                return MakeTextResult(id, Format("invalid_params: {} has no argument '{}'; it takes: {}", tool.name, key, takes.empty() ? String("none") : takes), true);
            }
            return {};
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
            if (String refusal = RefuseUnknownArgument(id, *tool, arguments); !refusal.empty()) {
                done(std::move(refusal));
                return;
            }
            if (tool->run == McpToolRun::Guide) {
                if (const Optional<String> topic = GetParamString(arguments, "topic"); topic && StringView(*topic) == kMcpAppTopic) {
                    CallAppCard(table, id, arguments, *tool, service, client, std::move(done), guard);
                    return;
                }
                done(AnswerGuide(*table, id, arguments));
                return;
            }
            if (tool->run == McpToolRun::Howto) {
                CallHowto(table, id, arguments, *tool, service, client, std::move(done), guard);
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
                    [table, id = String(id), tool, withScriptGuide, done = std::move(done)](const String& reply) mutable { done(MakeToolResult(*table, id, *tool, withScriptGuide, reply)); }, client);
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

        /// The `prompts/get` of @p params: the intro, the person's request when given, then the text of each recipe the prompt reads
        String AnswerPromptsGet(const McpTable& table, StringView id, JsonView params) {
            const auto refuse = [&table, id](StringView what) {
                const String names = StringUtils::Join(table.GetPrompts(), ", ", [](const McpPrompt& prompt) -> const String& { return prompt.name; });
                return MakeError(id, RpcError::kInvalidParams, Format("{}; the prompts are: {}", what, names));
            };
            const Optional<String> name = GetParamString(params, "name");
            if (!name) {
                return refuse("'name' of the prompt is a required string");
            }
            const McpPrompt* prompt = table.FindPrompt(*name);
            if (prompt == nullptr) {
                return refuse("there is no prompt of this name");
            }
            String request;
            const Optional<JsonView> given = FindParam(params, "arguments");
            if (given && !given->IsObject()) {
                return refuse("'arguments' is an object");
            }
            if (given) {
                String key;
                for (const JsonMember member : given->Members()) {
                    member.key.ReadText(key);
                    if (key != prompt->argument) {
                        return refuse(Format("the prompt '{}' has no argument '{}': it takes '{}'", prompt->name, key, prompt->argument));
                    }
                    if (!member.value.ReadText(request)) {
                        return refuse(Format("'{}' is a string", key));
                    }
                    if (request.size() > kPromptRequestMaxBytes) {
                        return refuse(Format("'{}' is at most {} bytes", key, kPromptRequestMaxBytes));
                    }
                }
            }
            // One blank line between the parts, whatever line ends the part before
            String text = prompt->intro;
            const auto appendPart = [&text](StringView part) {
                while (!text.empty() && text.back() == '\n') {
                    text.pop_back();
                }
                text.append("\n\n");
                text.append(part.data(), part.size());
            };
            if (!request.empty()) {
                appendPart(Format("Request: {}", request));
            }
            for (const McpPromptRead& read : prompt->reads) {
                appendPart(table.FindRecipe(read.topic, read.recipe)->text);
            }
            return MakeResponse(id, [prompt, &text](JsonWriter& writer) {
                writer.BeginObject();
                writer.Member("description", StringView(prompt->description));
                writer.Key("messages");
                writer.BeginArray();
                writer.BeginObject();
                writer.Key("content");
                writer.BeginObject();
                writer.Member("text", StringView(text));
                writer.Member("type", "text");
                writer.EndObject();
                writer.Member("role", "user");
                writer.EndObject();
                writer.EndArray();
                writer.EndObject();
            });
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
                if (!table.GetPrompts().empty()) {
                    writer.Key("prompts");
                    writer.BeginObject();
                    writer.EndObject();
                }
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
        } else if (!table->GetPrompts().empty() && StringView(*method) == McpMethods::kListPrompts) {
            done(MakeResponse(idText, [&table](JsonWriter& writer) { writer.Raw(table->GetPromptsListResult()); }));
        } else if (!table->GetPrompts().empty() && StringView(*method) == McpMethods::kGetPrompt) {
            done(AnswerPromptsGet(*table, idText, params));
        } else {
            done(MakeError(idText, RpcError::kMethodNotFound, "this method is not served"));
        }
    }

}  // namespace BECore
