// The MCP protocol of the editor over a ControlService with the scene and script methods: what a client of an agent sends and reads back.

#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Mcp/McpProtocol.h>
#include <BECore/Mcp/McpTable.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlStructure.h>
#include <BECore/Scene/SceneControlUndo.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/ControlTestSupport.h>
#include <Common/EditorCommandRecorder.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <LuauHost/ScriptControl.h>
#include <Widgets/EditorLayout/EditorCommandControl.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kMcpScenes = R"(
<SceneManager><scenes><scene type="Scene" name="Main"><nodes>
  <node name="Thing"><components><component type="TransformComponent" x="1" y="2"/></components></node>
</nodes></scene></scenes></SceneManager>)";

        /// A table of its own for the cases about recipes: the committed one has the whole guide, a test wants a few known sections. The recipes member and the closing brace follow
        constexpr const char* kRecipeTableHead = R"({
  "server":"t","instructions":"i","chat":{"instructions":"c","systemPrompt":"p"},"scriptGuide":"s",
  "tools":[{"name":"guide","description":"d","run":"guide","inputSchema":{"type":"object","properties":{"topic":{},"recipe":{}}},"renames":{},"writes":false,"endsGroup":false},
           {"name":"howto","description":"d","run":"howto","inputSchema":{"type":"object","properties":{"query":{}}},"renames":{},"writes":false,"endsGroup":false}],
  "guide":{"start":"# Start\n","tools":"# Tools\n","content":"# Content\n","errors":"# Errors\n"},"hints":{})";

        constexpr const char* kTwoRecipes = R"(,"recipes":[
  {"topic":"tools","recipe":"scene_set","title":"Setting a field","keywords":["set","field"],"text":"## Setting a field\nUse scene_set.\n"},
  {"topic":"tools","recipe":"undo","title":"Undo","keywords":["undo"],"text":"## Undo\nUse scene_undo.\n"}])";

        /// The `prompts` member over kTwoRecipes: one prompt that reads a recipe and one that reads both
        constexpr const char* kTwoPrompts = R"(,"prompts":[
  {"name":"set-it","title":"Set a field","description":"Sets a field.","argument":{"name":"request","description":"What to set"},"intro":"Set a field of a node.",
   "reads":[{"topic":"tools","recipe":"scene_set"}]},
  {"name":"set-and-undo","title":"Set, then undo","description":"Both.","argument":{"name":"request","description":"What to do"},"intro":"Do and undo.",
   "reads":[{"topic":"tools","recipe":"undo"},{"topic":"tools","recipe":"scene_set"}]}])";

        /// The recipes of the `howto` cases, in the order of the table. Between the two halves comes `codes`, whose first line is built in the test
        constexpr const char* kHowtoFirstRecipes = R"(,"recipes":[
  {"topic":"tools","recipe":"move_node","title":"Moving a node","keywords":["move node","reparent"],"text":"## Moving a node\nUse scene_move_node to reparent.\n"},
  {"topic":"tools","recipe":"undo","title":"Undo","keywords":["undo","history"],"text":"## Undo\nscene_undo steps back; a node moved earlier comes back.\n"},
  {"topic":"content","recipe":"paths","title":"Node paths","keywords":["path","address"],"text":"## Node paths\nA node is named by its path.\n"},
  {"topic":"content","recipe":"panel","title":"Reading a panel","keywords":["panel","ui"],"text":"## Reading a panel\nSee a node of the panel.\n"},
  {"topic":"errors","recipe":"codes","title":"What a refusal says","keywords":["refusal","code"],"text":"## What a refusal says\n\n)";
        constexpr const char* kHowtoLastRecipes = R"( tail node\n"},
  {"topic":"tools","recipe":"select","title":"Selecting","keywords":["select"],"text":"## Selecting\nPick a node\n"}])";

        /// The head of a table of rows that carry `next`; the tool rows of a case follow, then the closing of the table
        constexpr const char* kNextTableHead = R"({
  "server":"t","instructions":"i","chat":{"instructions":"c","systemPrompt":"p"},"scriptGuide":"s",
  "tools":[)";
        constexpr const char* kNextTableTail = R"(],
  "guide":{"start":"# Start\n","tools":"# Tools\n","content":"# Content\n","errors":"# Errors\n"},"hints":{"boom":"Try again."}})";

        /// A tool row of `run` with the extra members @p extra (JSON members with their leading comma, empty for none) and the schema's @p properties (a JSON object)
        String ToolRow(StringView name, StringView run, StringView extra, StringView properties = "{}") {
            return Format(R"({{"name":"{}","description":"d","run":"{}","inputSchema":{{"type":"object","properties":{}}},"renames":{{}},"writes":false,"endsGroup":false{}}})", name, run, properties,
                          extra);
        }

        class McpProtocolTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                auto table = McpTable::LoadEngine(CoreManager::GetFileSystem());
                ASSERT_TRUE(table.has_value()) << table.error().c_str();
                _table = std::move(*table);

                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(kMcpScenes));
                _manager = LoadTestScenes(deserializer);
                ASSERT_FALSE(deserializer.HasErrors());
                _manager->Initialize();
                // Outside the authoring mode a client may only name what the pool holds
                const PoolString fresh = "Fresh"_intern;
                ASSERT_FALSE(fresh.Empty());

                RegisterControlBuiltins(_service);
                const auto scene = [this] { return _manager->GetActiveScene(); };
                RegisterSceneControl(_service, scene, {}, &_history);
                RegisterSceneStructureControl(_service, scene, [] { return false; }, _history);
                RegisterSceneUndoControl(_service, scene, _history);
                RegisterScriptControl(_service);
                _client = _service.OpenLocalClient("mcp");
            }

            void TearDown() override {
                _history.Clear();
                _manager.Reset();
            }

            /// Serves @p recipes (the JSON of the `recipes` member with its comma, empty for none) from a small table instead of the engine's
            void UseRecipeTable(const char* recipes) {
                String json(kRecipeTableHead);
                json.append(recipes);
                json.append("}");
                const auto table = McpTable::Parse(json);
                ASSERT_TRUE(table.has_value()) << table.error().c_str();
                _table = *table;
            }

            /// Serves kTwoRecipes and the `prompts` member @p prompts (JSON with its comma) from a small table; false when the table is refused
            bool UsePromptTable(const char* prompts) {
                String json(kRecipeTableHead);
                json.append(kTwoRecipes);
                json.append(prompts);
                json.append("}");
                const auto table = McpTable::Parse(json);
                if (table) {
                    _table = *table;
                }
                return table.has_value();
            }

            /// The `howto` table: the first line of the body of `codes` is 159 bytes and a two-byte character that ends at byte 161
            void UseHowtoTable() {
                String recipes(kHowtoFirstRecipes);
                recipes.append(159, 'a');
                recipes.append("\xC3\xA9");
                recipes.append(kHowtoLastRecipes);
                UseRecipeTable(recipes.c_str());
            }

            /// The `recipe` members of the hits of `howto(query)`, in order; @p total gets its `total`
            Vector<String> Howto(StringView query, int64_t* total = nullptr) {
                const ControlReply reply = CallTool("howto", Format(R"({{"query":"{}"}})", query));
                EXPECT_FALSE(IsToolError(reply)) << ContentOf(reply, "text").c_str();
                const ControlReply answer(ContentOf(reply, "text"));
                if (total != nullptr) {
                    *total = IntOf(answer.View(), "total").value_or(-1);
                }
                Vector<String> recipes;
                for (const JsonView hit : MemberOf(answer.View(), "hits").Items()) {
                    recipes.push_back(StringOf(hit, "recipe"));
                }
                return recipes;
            }

            /// Sends @p message and runs the main-thread side; `_answered` says whether the protocol has called back
            void Send(StringView message, McpCallGuard guard = {}) {
                _answered = false;
                _response.reset();
                HandleMcpMessage(
                    _table, message, _service, _client,
                    [this](Optional<String> response) {
                        EXPECT_FALSE(_answered);
                        _answered = true;
                        _response = std::move(response);
                    },
                    std::move(guard));
                _service.Drain();
            }

            /// The text of the answer of `howto(query)` with the guard @p guard round its post; the result is no error
            ControlReply HowtoAnswer(StringView query, McpCallGuard guard = {}) {
                Send(Format(R"({{"jsonrpc":"2.0","id":7,"method":"tools/call","params":{{"name":"howto","arguments":{{"query":"{}"}}}}}})", query), std::move(guard));
                const ControlReply reply(Require(_response));
                EXPECT_FALSE(IsToolError(reply)) << ContentOf(reply, "text").c_str();
                return ControlReply(ContentOf(reply, "text"));
            }

            /// Serves the rows @p rows (JSON, comma separated) instead of the engine's table
            void UseNextTable(StringView rows) {
                String json(kNextTableHead);
                json.append(rows.data(), rows.size());
                json.append(kNextTableTail);
                const auto table = McpTable::Parse(json);
                ASSERT_TRUE(table.has_value()) << table.error().c_str();
                _table = *table;
            }

            /// Makes the method @p name answer @p result (JSON text) as it is
            void Answers(StringView name, StringView result) {
                _service.RegisterHandler(name, [result = String(result)](ControlCall& call) { call.Reply([&result](JsonWriter& writer) { writer.Raw(result); }); });
            }

            /// The text of the answer of the call of @p name
            String AnswerOf(StringView name) {
                return ContentOf(CallTool(name), "text");
            }

            /// An `editor_commands` that answers the same @p rows (the JSON of the array) to every query, as the editor does for a palette that matches
            void RegisterCommandRows(StringView rows) {
                _service.RegisterHandler("editor_commands", [rows = String(rows)](ControlCall& call) {
                    call.Reply([&rows](JsonWriter& writer) {
                        writer.BeginObject();
                        writer.Key("rows");
                        writer.Raw(rows);
                        writer.EndObject();
                    });
                });
            }

            static Vector<String> MembersOf(const ControlReply& answer, StringView member, StringView key) {
                Vector<String> names;
                for (const JsonView row : MemberOf(answer.View(), member).Items()) {
                    names.push_back(StringOf(row, key));
                }
                return names;
            }

            /// The answer of the request @p method with @p params (JSON text, empty for none)
            ControlReply Request(StringView method, StringView params = {}) {
                String message = Format(R"({{"jsonrpc":"2.0","id":7,"method":"{}")", method);
                if (!params.empty()) {
                    message.append(R"(,"params":)");
                    message.append(params.data(), params.size());
                }
                message.append("}");
                Send(message);
                return ControlReply(Require(_response));
            }

            ControlReply CallTool(StringView name, StringView arguments = "{}") {
                return Request("tools/call", Format(R"({{"name":"{}","arguments":{}}})", name, arguments));
            }

            static String ContentOf(const ControlReply& reply, StringView member) {
                const JsonView content = MemberOf(reply.Result(), "content");
                for (const JsonView item : content.Items()) {
                    return StringOf(item, member);
                }
                return {};
            }

            static bool IsToolError(const ControlReply& reply) {
                return BoolOf(reply.Result(), "isError").value_or(false);
            }

            static int64_t ErrorCodeOf(const ControlReply& reply) {
                return IntOf(MemberOf(reply.View(), "error"), "code").value_or(0);
            }

            /// Replaces the handler of @p method with one that keeps the params it was given
            void Record(StringView method) {
                _service.RegisterHandler(method, [this](ControlCall& call) {
                    _recorded = String(call.Params().Raw());
                    call.ReplyEmpty();
                });
            }

            IntrusivePtr<McpTable> _table;
            SceneEditHistory _history;  // before the service: its handlers hold it
            IntrusivePtr<SceneManager> _manager;
            ControlService _service;
            IntrusivePtr<ControlClient> _client;
            Optional<String> _response;
            bool _answered = false;
            String _recorded;
        };

    }  // namespace

    TEST_F(McpProtocolTest, InitializeAnswersTheRevisionTheClientAskedForOrTheNewestOfTheHandshake) {
        const ControlReply known = Request("initialize", R"({"protocolVersion":"2025-03-26","capabilities":{}})");
        EXPECT_EQ(StringOf(known.Result(), "protocolVersion"), "2025-03-26");
        EXPECT_EQ(StringOf(MemberOf(known.Result(), "serverInfo"), "name"), _table->GetServerName());
        EXPECT_EQ(StringOf(known.Result(), "instructions"), _table->GetInstructions());
        EXPECT_TRUE(MemberOf(MemberOf(known.Result(), "capabilities"), "tools").IsObject());

        EXPECT_EQ(StringOf(Request("initialize", R"({"protocolVersion":"2026-07-28"})").Result(), "protocolVersion"), "2025-11-25");
    }

    TEST_F(McpProtocolTest, TheInstructionsNameTheProgramInALineAfterTheFirst) {
        const auto linesOf = [this](StringView name) {
            McpAppIdentity identity;
            identity.name = String(name);
            auto table = McpTable::LoadEngine(CoreManager::GetFileSystem(), identity);
            EXPECT_TRUE(table.has_value()) << table.error().c_str();
            _table = std::move(*table);
            const String instructions = StringOf(Request("initialize", R"({"protocolVersion":"2025-11-25"})").Result(), "instructions");
            const size_t second = instructions.find('\n') + 1;
            return instructions.substr(second, instructions.find('\n', second) - second);
        };
        EXPECT_EQ(linesOf("Maps"), R"(This editor runs "Maps"; guide("app") says what it is.)");
        EXPECT_EQ(linesOf(""), R"(guide("app") says what program this editor runs.)");
    }

    TEST_F(McpProtocolTest, TheGuideTopicAppAsksTheEditorForTheCardOfTheProgram) {
        McpAppIdentity identity;
        identity.name = "Maps";
        auto table = McpTable::LoadEngine(CoreManager::GetFileSystem(), identity);
        ASSERT_TRUE(table.has_value()) << table.error().c_str();
        _table = std::move(*table);
        const auto cardOf = [this] {
            const ControlReply reply = CallTool("guide", R"({"topic":"app","recipe":""})");
            EXPECT_FALSE(IsToolError(reply)) << ContentOf(reply, "text").c_str();
            const String text = ContentOf(reply, "text");
            return ControlReply(text.substr(text.find('\n') + 1));
        };

        // The Play run mode: no `app_card`
        const ControlReply alone = cardOf();
        EXPECT_EQ(StringOf(alone.View(), "name"), "Maps");
        EXPECT_TRUE(alone.View().Find("note"));

        Answers("app_card", R"({"documents":[{"kind":"map","names":["a"]}],"panels":[]})");
        const ControlReply card = cardOf();
        EXPECT_EQ(MemberOf(card.View(), "documents").Size(), 1u);
        EXPECT_FALSE(card.View().Find("note"));

        const ControlReply withRecipe = CallTool("guide", R"({"topic":"app","recipe":"undo"})");
        EXPECT_TRUE(IsToolError(withRecipe));
        EXPECT_NE(ContentOf(withRecipe, "text").find("invalid_params"), String::npos);
        EXPECT_NE(ContentOf(CallTool("guide", R"({"topic":"nothing"})"), "text").find(", app"), String::npos);
    }

    TEST_F(McpProtocolTest, WhatIsNoRequestOfTheProtocolGetsTheErrorOfJsonRpc) {
        struct Case {
            StringView message;
            int64_t code;
            StringView id;
        };
        const String deep = Format("{}{}", String(ControlService::kMaxRequestDepth + 1, '['), String(ControlService::kMaxRequestDepth + 1, ']'));
        const Case cases[] = {
            {"{", -32700, "null"},
            {deep, -32600, "null"},
            {R"([{"jsonrpc":"2.0","id":1,"method":"ping"}])", -32600, "null"},
            {R"({"jsonrpc":"2.0","id":true,"method":"ping"})", -32600, "null"},
            {R"({"id":1,"method":"ping"})", -32600, "1"},
            {R"({"jsonrpc":"2.0","id":1})", -32600, "1"},
            {R"({"jsonrpc":"2.0","id":"a","method":"ping","params":[]})", -32602, R"("a")"},
            // What a client of a newer revision opens with: it falls back to `initialize` on this
            {R"({"jsonrpc":"2.0","id":1,"method":"server/discover"})", -32601, "1"},
        };
        for (const Case& test : cases) {
            Send(test.message);
            const ControlReply reply(Require(_response));
            EXPECT_EQ(ErrorCodeOf(reply), test.code) << test.message.data();
            EXPECT_EQ(reply.IdText(), test.id) << test.message.data();
        }
        EXPECT_TRUE(Request("ping").Result().IsObject());
    }

    TEST_F(McpProtocolTest, ANotificationAndAResponseGetNoAnswerAndRunNothing) {
        Record("scene_add_node");
        for (const StringView message :
             {StringView(R"({"jsonrpc":"2.0","method":"notifications/initialized"})"),
              StringView(R"({"jsonrpc":"2.0","method":"tools/call","params":{"name":"scene_add_node","arguments":{"name":"Fresh"}}})"), StringView(R"({"jsonrpc":"2.0","id":1,"result":{}})")}) {
            Send(message);
            EXPECT_TRUE(_answered);
            EXPECT_FALSE(_response.has_value()) << message.data();
        }
        EXPECT_TRUE(_recorded.empty());
    }

    TEST_F(McpProtocolTest, ListsTheToolsOfTheTableWithTheirSchemas) {
        const ControlReply reply = Request("tools/list");
        const JsonView tools = MemberOf(reply.Result(), "tools");
        ASSERT_EQ(tools.Size(), _table->GetTools().size());
        size_t index = 0;
        for (const JsonView tool : tools.Items()) {
            EXPECT_EQ(StringOf(tool, "name"), _table->GetTools()[index++].name);
            EXPECT_FALSE(StringOf(tool, "description").empty());
            EXPECT_TRUE(MemberOf(tool, "inputSchema").IsObject());
        }
    }

    TEST_F(McpProtocolTest, AToolCallRunsTheMethodAsTheClientAndAnswersItsResult) {
        const ControlReply added = CallTool("scene_add_node", R"({"name":"Fresh"})");
        EXPECT_FALSE(IsToolError(added));
        const ControlReply answer(ContentOf(added, "text"));
        EXPECT_EQ(StringOf(answer.View(), "node"), "Fresh");

        const ControlReply history(ContentOf(CallTool("history"), "text"));
        EXPECT_NE(String(history.Text()).find(R"("author":"mcp")"), String::npos) << history.Text().data();
    }

    TEST_F(McpProtocolTest, AMethodThatIsNoToolOfTheTableIsNeverPosted) {
        size_t calls = 0;
        const auto count = [&calls](ControlCall& call) {
            ++calls;
            call.ReplyEmpty();
        };
        for (const StringView name : {StringView("quit"), StringView("call_method"), StringView("batch"), StringView("set_property")}) {
            _service.RegisterHandler(name, count);
            EXPECT_EQ(ErrorCodeOf(CallTool(name)), -32602) << name.data();
            EXPECT_FALSE(_service.HasQueuedRequests());
        }
        EXPECT_EQ(calls, 0u);
        EXPECT_EQ(ErrorCodeOf(Request("quit")), -32601);
    }

    TEST_F(McpProtocolTest, ANullArgumentIsLeftOutUnlessTheSchemaRequiresIt) {
        Record("scene_add_node");
        CallTool("scene_add_node", R"({"name":"Fresh","parent":null,"index":null})");
        EXPECT_EQ(_recorded, R"({"name":"Fresh"})");

        // Its `null` parent is the scene root, not an argument left out
        Record("scene_move_node");
        CallTool("scene_move_node", R"({"node":3,"parent":null})");
        EXPECT_EQ(_recorded, R"({"node":3,"parent":null})");
    }

    TEST_F(McpProtocolTest, AnArgumentReachesTheMethodUnderTheNameTheMethodReads) {
        Record("viewport_screenshot");
        CallTool("viewport_screenshot", R"({"max_size":64})");
        EXPECT_EQ(_recorded, R"({"maxSize":64})");
    }

    TEST_F(McpProtocolTest, ADefaultOfTheRowIsSentUnlessTheClientGaveTheArgument) {
        const String row = ToolRow("probe", "call", R"(,"defaults":{"scope":"app"})", R"({"kind":{"type":"string"},"scope":{"type":"string"}})");
        ASSERT_NO_FATAL_FAILURE(UseNextTable(row));
        Record("probe");
        CallTool("probe", R"({"kind":"config"})");
        EXPECT_EQ(_recorded, R"({"kind":"config","scope":"app"})");

        CallTool("probe", R"({"scope":"all"})");
        EXPECT_EQ(_recorded, R"({"scope":"all"})");

        CallTool("probe", R"({"scope":null})");
        EXPECT_EQ(_recorded, R"({"scope":"app"})");
    }

    TEST_F(McpProtocolTest, ATableRefusesADefaultThatIsNoText) {
        for (const StringView extra : {StringView(R"(,"defaults":{"scope":1})"), StringView(R"(,"defaults":[])")}) {
            const auto table = McpTable::Parse(String(kNextTableHead) + ToolRow("probe", "call", extra) + kNextTableTail);
            EXPECT_FALSE(table.has_value()) << extra.data();
        }
    }

    TEST_F(McpProtocolTest, AnArgumentTheSchemaLacksRefusesTheCallAndPostsNothing) {
        const String before = ContentOf(CallTool("history"), "text");
        const ControlReply refused = CallTool("scene_add_node", R"({"name":"Fresh","bogus":1})");
        EXPECT_TRUE(IsToolError(refused));
        EXPECT_EQ(ContentOf(refused, "text"), "invalid_params: scene_add_node has no argument 'bogus'; it takes: components, index, layer, name, parent");
        EXPECT_EQ(ContentOf(CallTool("history"), "text"), before);
        EXPECT_EQ(ErrorCodeOf(refused), 0);

        // A `null` value is a member too
        EXPECT_TRUE(IsToolError(CallTool("scene_add_node", R"({"name":"Fresh","bogus":null})")));
    }

    TEST_F(McpProtocolTest, ARefusalOfAnArgumentGoesBeforeTheGuardAndForEveryKindOfRow) {
        size_t guarded = 0;
        const auto guard = [&guarded](const McpTool&, FunctionRef<void()> post) {
            ++guarded;
            post();
        };
        Send(R"({"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"scene_add_node","arguments":{"name":"Fresh","bogus":1}}})", guard);
        EXPECT_TRUE(IsToolError(ControlReply(Require(_response))));
        EXPECT_EQ(guarded, 0u);

        const ControlReply noArguments = CallTool("status", R"({"verbose":true})");
        EXPECT_TRUE(IsToolError(noArguments));
        EXPECT_EQ(ContentOf(noArguments, "text"), "invalid_params: status has no argument 'verbose'; it takes: none");

        const ControlReply guide = CallTool("guide", R"({"topic":"start","page":2})");
        EXPECT_TRUE(IsToolError(guide));
        EXPECT_EQ(ContentOf(guide, "text"), "invalid_params: guide has no argument 'page'; it takes: recipe, topic");
        EXPECT_TRUE(IsToolError(CallTool("howto", R"({"query":"move a node","limit":1})")));
        EXPECT_TRUE(IsToolError(CallTool("script_guide", R"({"kind":"x"})")));
        EXPECT_TRUE(IsToolError(CallTool("viewport_screenshot", R"({"extra":1})")));
    }

    TEST_F(McpProtocolTest, ARenamedArgumentIsKnownByTheNameOfTheToolAndTheMethodsNameIsRefused) {
        Record("viewport_screenshot");
        CallTool("viewport_screenshot", R"({"max_size":64})");
        EXPECT_EQ(_recorded, R"({"maxSize":64})");

        _recorded.clear();
        const ControlReply refused = CallTool("viewport_screenshot", R"({"maxSize":64})");
        EXPECT_TRUE(IsToolError(refused));
        EXPECT_EQ(ContentOf(refused, "text"), "invalid_params: viewport_screenshot has no argument 'maxSize'; it takes: every, frames, max_size, node, position, target, ui, view");
        EXPECT_TRUE(_recorded.empty());
    }

    TEST_F(McpProtocolTest, AddComponentTakesComponentAsItsSiblingsDoAndSendsTheMethodsType) {
        Record("scene_add_component");
        CallTool("scene_add_component", R"({"node":"Cell","component":"SpriteRendererComponent"})");
        EXPECT_EQ(_recorded, R"({"node":"Cell","type":"SpriteRendererComponent"})");

        _recorded.clear();
        const ControlReply refused = CallTool("scene_add_component", R"({"node":"Cell","type":"SpriteRendererComponent"})");
        EXPECT_TRUE(IsToolError(refused));
        EXPECT_EQ(ContentOf(refused, "text"), "invalid_params: scene_add_component has no argument 'type'; it takes: component, node");
        EXPECT_TRUE(_recorded.empty());
    }

    TEST_F(McpProtocolTest, ARefusalOfTheEditorIsAResultTheModelReadsWithTheHint) {
        const ControlReply reply = CallTool("scene_get", R"({"node":"Nope","component":"TransformComponent"})");
        EXPECT_TRUE(IsToolError(reply));
        const String text = ContentOf(reply, "text");
        EXPECT_TRUE(StringView(text).starts_with("node_not_found: ")) << text.c_str();
        EXPECT_NE(text.find(Require(_table->FindHint("node_not_found"))), String::npos) << text.c_str();
    }

    TEST_F(McpProtocolTest, ARowWithNextAnswersItsObjectAsItIsAndNextLast) {
        const String row = ToolRow("probe", "call", R"(,"next":"read it with `probe_get`")");
        ASSERT_NO_FATAL_FAILURE(UseNextTable(row));
        Answers("probe", R"({"b":[1,{"c":"é\n"}],"a":null,"z":2})");
        EXPECT_EQ(AnswerOf("probe"), R"({"b":[1,{"c":"é\n"}],"a":null,"z":2,"next":"read it with `probe_get`"})");

        Answers("probe", "{}");
        EXPECT_EQ(AnswerOf("probe"), R"({"next":"read it with `probe_get`"})");
    }

    TEST_F(McpProtocolTest, ARowWithoutNextAnswersExactlyWhatTheMethodWrote) {
        const String row = ToolRow("probe", "call", "");
        ASSERT_NO_FATAL_FAILURE(UseNextTable(row));
        Answers("probe", R"({"a":1})");
        EXPECT_EQ(AnswerOf("probe"), R"({"a":1})");
    }

    TEST_F(McpProtocolTest, NextWhenAddsNextOnlyWhenTheMemberIsThereAndNeitherNullNorFalse) {
        const String row = ToolRow("probe", "call", R"(,"next":"n","nextWhen":"started")");
        ASSERT_NO_FATAL_FAILURE(UseNextTable(row));
        for (const StringView with : {StringView(R"({"started":true})"), StringView(R"({"started":"job"})"), StringView(R"({"started":0})")}) {
            Answers("probe", with);
            EXPECT_NE(AnswerOf("probe").find(R"("next":"n")"), String::npos) << with.data();
        }
        for (const StringView without : {StringView(R"({"id":1})"), StringView(R"({"started":false})"), StringView(R"({"started":null})")}) {
            Answers("probe", without);
            EXPECT_EQ(AnswerOf("probe"), String(without)) << without.data();
        }
    }

    TEST_F(McpProtocolTest, NextIsNotAddedToWhatIsNoObjectNorToARefusalNorToAnObjectThatHasOne) {
        const String row = ToolRow("probe", "call", R"(,"next":"n")");
        ASSERT_NO_FATAL_FAILURE(UseNextTable(row));
        for (const StringView result : {StringView("[1,2]"), StringView(R"("text")"), StringView("7"), StringView("null")}) {
            Answers("probe", result);
            EXPECT_EQ(AnswerOf("probe"), String(result)) << result.data();
        }

        Answers("probe", R"({"a":1,"next":"its own"})");
        EXPECT_EQ(AnswerOf("probe"), R"({"a":1,"next":"its own"})");

        _service.RegisterHandler("probe", [](ControlCall& call) { call.Fail("boom", "it broke"); });
        const ControlReply refused = CallTool("probe");
        EXPECT_TRUE(IsToolError(refused));
        EXPECT_EQ(ContentOf(refused, "text"), "boom: it broke\nTry again.");
    }

    TEST_F(McpProtocolTest, TheGuideAndHowtoRowsAddNoNextEvenWhenTheTableGivesOne) {
        const String guide = ToolRow("guide", "guide", R"(,"next":"n")", R"({"topic":{}})");
        const String howto = ToolRow("howto", "howto", R"(,"next":"n")", R"({"query":{}})");
        ASSERT_NO_FATAL_FAILURE(UseNextTable(guide + "," + howto));
        EXPECT_EQ(ContentOf(CallTool("guide", R"({"topic":"tools"})"), "text"), "# Tools\n");
        const String answer = ContentOf(CallTool("howto", R"({"query":"anything"})"), "text");
        EXPECT_EQ(answer.find("\"next\""), String::npos) << answer.c_str();
    }

    TEST_F(McpProtocolTest, ATableRefusesANextThatIsNoTextAndANextWhenWithoutNext) {
        for (const StringView extra : {StringView(R"(,"next":1)"), StringView(R"(,"next":"n","nextWhen":2)"), StringView(R"(,"nextWhen":"started")"), StringView(R"(,"next":null)")}) {
            String json(kNextTableHead);
            json.append(ToolRow("probe", "call", extra));
            json.append(kNextTableTail);
            const auto table = McpTable::Parse(json);
            ASSERT_FALSE(table.has_value()) << extra.data();
            EXPECT_NE(table.error().find("'tools'"), String::npos) << table.error().c_str();
        }
    }

    TEST_F(McpProtocolTest, ATableWithNeitherNextNorNextWhenParsesAndStaysOutOfToolsList) {
        const String plain = ToolRow("probe", "call", "");
        EXPECT_TRUE(McpTable::Parse(String(kNextTableHead) + plain + kNextTableTail).has_value());

        const String row = ToolRow("probe", "call", R"(,"next":"the secret next","nextWhen":"started")");
        ASSERT_NO_FATAL_FAILURE(UseNextTable(row));
        EXPECT_EQ(_table->GetToolsListResult().find("secret"), String::npos);
        EXPECT_EQ(_table->GetToolsListResult().find("nextWhen"), String::npos);
    }

    TEST_F(McpProtocolTest, ADeferredCallAnswersWhenItsFramesHavePassedAndAPictureIsAnImage) {
        _service.RegisterHandler("viewport_screenshot", [](ControlCall& call) {
            call.DeferFrames(2, [](ControlCall& done) {
                done.Reply([](JsonWriter& writer) {
                    writer.BeginObject();
                    writer.Member("png_base64", "QUJD");
                    writer.EndObject();
                });
            });
        });
        Send(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"viewport_screenshot"}})");
        _service.EndFrame();
        EXPECT_FALSE(_answered);
        _service.EndFrame();
        const ControlReply reply(Require(_response));
        EXPECT_EQ(ContentOf(reply, "type"), "image");
        EXPECT_EQ(ContentOf(reply, "mimeType"), "image/png");
        EXPECT_EQ(ContentOf(reply, "data"), "QUJD");
        EXPECT_EQ(ContentOf(reply, "text"), "") << "an answer with no note is the picture alone";
    }

    TEST_F(McpProtocolTest, APictureWithANoteIsTheImageAndThenTheNote) {
        _service.RegisterHandler("viewport_screenshot", [](ControlCall& call) {
            call.Reply([](JsonWriter& writer) {
                writer.BeginObject();
                writer.Member("note", "no 3D here");
                writer.Member("png_base64", "QUJD");
                writer.EndObject();
            });
        });

        Send(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"viewport_screenshot"}})");

        const ControlReply reply(Require(_response));
        Vector<String> types;
        Vector<String> texts;
        for (const JsonView item : MemberOf(reply.Result(), "content").Items()) {
            types.push_back(StringOf(item, "type"));
            texts.push_back(StringOf(item, "text"));
        }
        EXPECT_EQ(types, (Vector<String>{"image", "text"}));
        EXPECT_EQ(Back(texts), "no 3D here");
    }

    TEST_F(McpProtocolTest, AnEditorCommandOverTheRealControlAnswersAfterItsFrameAndADeniedRowIsARefusedResult) {
        RegisterEditorCommandControl(_service, [] { return GetEditorCommands(); }, [] { return Vector<String>(); });
        EditorCommandRecorder listener;

        Send(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"editor_command","arguments":{"id":"edit.undo"}}})");
        EXPECT_FALSE(_answered) << "the answer is the frame's, not the handler's";
        _service.EndFrame();
        ASSERT_TRUE(_answered);
        const ControlReply ran(ContentOf(ControlReply(Require(_response)), "text"));
        EXPECT_EQ(BoolOf(ran.View(), "ran"), true);
        EXPECT_EQ(StringOf(ran.View(), "command"), "edit.undo");
        ASSERT_EQ(listener.recorded.size(), 1u);
        EXPECT_EQ(listener.recorded.front().commandId.ToStringView(), "edit.undo");

        const ControlReply denied = CallTool("editor_command", R"({"id":"terminal.newChat"})");
        EXPECT_TRUE(IsToolError(denied));
        EXPECT_TRUE(StringView(ContentOf(denied, "text")).starts_with("command_denied: ")) << ContentOf(denied, "text").c_str();
        EXPECT_EQ(listener.recorded.size(), 1u) << "a denied row reaches no subscriber";
        UnregisterEditorCommandControl(_service);
    }

    TEST_F(McpProtocolTest, AnEditorThatShutsDownAnswersTheCallThatWaits) {
        _service.RegisterHandler("scene_tree", [](ControlCall& call) { call.DeferFrames(100, [](ControlCall& done) { done.ReplyEmpty(); }); });
        Send(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"scene_tree"}})");
        EXPECT_FALSE(_answered);
        _service.Shutdown();
        const ControlReply reply(Require(_response));
        EXPECT_TRUE(IsToolError(reply));
        EXPECT_TRUE(StringView(ContentOf(reply, "text")).starts_with("shutting_down: "));
    }

    TEST_F(McpProtocolTest, TheGuideIsAnsweredFromTheTableWithoutTheEditor) {
        _service.Shutdown();
        EXPECT_EQ(ContentOf(CallTool("guide"), "text"), Require(_table->FindTopic("start")));
        EXPECT_EQ(ContentOf(CallTool("guide", R"({"topic":"content"})"), "text"), Require(_table->FindTopic("content")));

        const ControlReply unknown = CallTool("guide", R"({"topic":"testing"})");
        EXPECT_TRUE(IsToolError(unknown));
        EXPECT_NE(ContentOf(unknown, "text").find(_table->GetTopicNames()), String::npos);
    }

    TEST_F(McpProtocolTest, TheGuideAnswersOneRecipeOfATopic) {
        ASSERT_NO_FATAL_FAILURE(UseRecipeTable(kTwoRecipes));
        _service.Shutdown();
        EXPECT_EQ(_table->GetRecipes().size(), 2u);

        const ControlReply reply = CallTool("guide", R"({"topic":"tools","recipe":"undo"})");
        EXPECT_FALSE(IsToolError(reply));
        EXPECT_EQ(ContentOf(reply, "text"), "## Undo\nUse scene_undo.\n");
        EXPECT_EQ(ContentOf(CallTool("guide", R"({"topic":"tools","recipe":null})"), "text"), "# Tools\n");
        const ControlReply empty = CallTool("guide", R"({"topic":"tools","recipe":""})");
        EXPECT_FALSE(IsToolError(empty));
        EXPECT_EQ(ContentOf(empty, "text"), "# Tools\n");
    }

    TEST_F(McpProtocolTest, TheGuideTakesARecipeByItsTitleInAnyAsciiCase) {
        ASSERT_NO_FATAL_FAILURE(UseRecipeTable(kTwoRecipes));

        const ControlReply reply = CallTool("guide", R"({"topic":"tools","recipe":"setting a FIELD"})");
        EXPECT_FALSE(IsToolError(reply));
        EXPECT_EQ(ContentOf(reply, "text"), "## Setting a field\nUse scene_set.\n");
        EXPECT_TRUE(IsToolError(CallTool("guide", R"({"topic":"content","recipe":"Setting a field"})"))) << "a title is of its topic";
    }

    TEST_F(McpProtocolTest, AGuideRecipeThatDoesNotExistListsTheTopicsRecipes) {
        ASSERT_NO_FATAL_FAILURE(UseRecipeTable(kTwoRecipes));

        const ControlReply unknown = CallTool("guide", R"({"topic":"tools","recipe":"nothing"})");
        EXPECT_TRUE(IsToolError(unknown));
        EXPECT_NE(ContentOf(unknown, "text").find("scene_set, undo"), String::npos) << ContentOf(unknown, "text").c_str();

        const ControlReply bare = CallTool("guide", R"({"topic":"start","recipe":"undo"})");
        EXPECT_TRUE(IsToolError(bare));
        EXPECT_NE(ContentOf(bare, "text").find("none"), String::npos);

        const ControlReply noTopic = CallTool("guide", R"({"recipe":"undo"})");
        EXPECT_TRUE(IsToolError(noTopic));
        EXPECT_TRUE(StringView(ContentOf(noTopic, "text")).starts_with("invalid_params: ")) << ContentOf(noTopic, "text").c_str();

        const ControlReply notText = CallTool("guide", R"({"topic":"tools","recipe":3})");
        EXPECT_TRUE(IsToolError(notText));
        EXPECT_TRUE(StringView(ContentOf(notText, "text")).starts_with("invalid_params: "));
    }

    TEST_F(McpProtocolTest, ATableWithoutRecipesParsesAndAnswersTheWholeTopic) {
        ASSERT_NO_FATAL_FAILURE(UseRecipeTable(""));
        EXPECT_TRUE(_table->GetRecipes().empty());
        EXPECT_EQ(_table->FindRecipe("tools", "undo"), nullptr);
        EXPECT_EQ(ContentOf(CallTool("guide", R"({"topic":"tools"})"), "text"), "# Tools\n");
    }

    TEST_F(McpProtocolTest, ARecipeWithAMissingMemberIsAWrongTable) {
        constexpr StringView complete = R"({"topic":"tools","recipe":"undo","title":"Undo","keywords":["undo"],"text":"t"})";
        for (const StringView member : {StringView("topic"), StringView("recipe"), StringView("title"), StringView("keywords"), StringView("text")}) {
            String json(kRecipeTableHead);
            json.append(R"(,"recipes":[)");
            // Renaming the member leaves the item with a key the parser never reads
            String item(complete);
            item.replace(item.find(Format("\"{}\"", member)), member.size() + 2, "\"other\"");
            json.append(item);
            json.append("]}");
            const auto table = McpTable::Parse(json);
            ASSERT_FALSE(table.has_value()) << member.data();
            EXPECT_NE(table.error().find("'recipes'"), String::npos) << table.error().c_str();
        }
    }

    TEST_F(McpProtocolTest, PromptsAreListedInTheOrderOfTheTableAndTheInitializeAdvertisesThem) {
        ASSERT_TRUE(UsePromptTable(kTwoPrompts));
        _service.Shutdown();

        const ControlReply listed = Request("prompts/list");
        const JsonView prompts = MemberOf(listed.Result(), "prompts");
        ASSERT_EQ(prompts.Size(), 2u);
        Vector<String> names;
        for (const JsonView prompt : prompts.Items()) {
            names.push_back(StringOf(prompt, "name"));
            EXPECT_FALSE(StringOf(prompt, "title").empty());
            EXPECT_FALSE(StringOf(prompt, "description").empty());
            const JsonView argument = *MemberOf(prompt, "arguments").Items().begin();
            EXPECT_EQ(StringOf(argument, "name"), "request");
            EXPECT_EQ(BoolOf(argument, "required"), false);
        }
        EXPECT_EQ(names, (Vector<String>{"set-it", "set-and-undo"}));

        const ControlReply init = Request("initialize", R"({"protocolVersion":"2025-11-25"})");
        EXPECT_TRUE(MemberOf(MemberOf(init.Result(), "capabilities"), "prompts").IsObject());
    }

    TEST_F(McpProtocolTest, APromptIsTheIntroTheRequestAndTheTextsOfItsRecipesInOrder) {
        ASSERT_TRUE(UsePromptTable(kTwoPrompts));
        _service.Shutdown();

        const auto textOf = [this](StringView params) {
            const ControlReply reply = Request("prompts/get", params);
            const JsonView message = *MemberOf(reply.Result(), "messages").Items().begin();
            EXPECT_EQ(StringOf(message, "role"), "user");
            EXPECT_EQ(StringOf(MemberOf(message, "content"), "type"), "text");
            return StringOf(MemberOf(message, "content"), "text");
        };
        EXPECT_EQ(textOf(R"({"name":"set-it"})"), "Set a field of a node.\n\n## Setting a field\nUse scene_set.\n");
        EXPECT_EQ(textOf(R"({"name":"set-and-undo","arguments":{"request":"make it 5"}})"), "Do and undo.\n\nRequest: make it 5\n\n## Undo\nUse scene_undo.\n\n## Setting a field\nUse scene_set.\n");
        // The request is the person's text: braces and quotes stay as written
        EXPECT_EQ(textOf(R"({"name":"set-it","arguments":{"request":"{}{0} \"q\""}})"), "Set a field of a node.\n\nRequest: {}{0} \"q\"\n\n## Setting a field\nUse scene_set.\n");
        EXPECT_EQ(textOf(R"({"name":"set-it","arguments":{}})"), textOf(R"({"name":"set-it"})"));
        const ControlReply described = Request("prompts/get", R"({"name":"set-it"})");
        EXPECT_EQ(StringOf(described.Result(), "description"), "Sets a field.");
    }

    TEST_F(McpProtocolTest, APromptGetThatIsNoneOfTheTablesPromptsIsInvalidParamsThatNamesThem) {
        ASSERT_TRUE(UsePromptTable(kTwoPrompts));
        const String tooLong = Format(R"({{"name":"set-it","arguments":{{"request":"{}"}}}})", String(2001, 'a'));
        const String atLimit = Format(R"({{"name":"set-it","arguments":{{"request":"{}"}}}})", String(2000, 'a'));
        const StringView bad[] = {R"({})",
                                  R"({"name":3})",
                                  R"({"name":"nothing"})",
                                  R"({"name":"set-it","arguments":[]})",
                                  R"({"name":"set-it","arguments":{"other":"x"}})",
                                  R"({"name":"set-it","arguments":{"request":5}})",
                                  R"({"name":"set-it","arguments":{"request":null}})",
                                  tooLong};
        for (const StringView params : bad) {
            const ControlReply reply = Request("prompts/get", params);
            EXPECT_EQ(ErrorCodeOf(reply), -32602) << params.data();
            EXPECT_NE(StringOf(MemberOf(reply.View(), "error"), "message").find("set-it, set-and-undo"), String::npos) << params.data();
        }
        EXPECT_EQ(ErrorCodeOf(Request("prompts/get", atLimit)), 0);
        const ControlReply noParams = Request("prompts/get");
        EXPECT_EQ(ErrorCodeOf(noParams), -32602);
    }

    TEST_F(McpProtocolTest, ATableWithoutPromptsKeepsTheMethodsUnservedAndAdvertisesNone) {
        ASSERT_NO_FATAL_FAILURE(UseRecipeTable(kTwoRecipes));

        EXPECT_TRUE(_table->GetPrompts().empty());
        EXPECT_EQ(ErrorCodeOf(Request("prompts/list")), -32601);
        EXPECT_EQ(ErrorCodeOf(Request("prompts/get", R"({"name":"set-it"})")), -32601);
        const ControlReply init = Request("initialize", R"({"protocolVersion":"2025-11-25"})");
        EXPECT_FALSE(MemberOf(init.Result(), "capabilities").Find("prompts"));
    }

    TEST_F(McpProtocolTest, APromptTheTableCannotServeIsAWrongTable) {
        constexpr StringView complete = R"({"name":"p","title":"T","description":"D","argument":{"name":"request","description":"R"},"intro":"I","reads":[{"topic":"tools","recipe":"undo"}]})";
        const auto parses = [](StringView prompts) {
            String json(kRecipeTableHead);
            json.append(kTwoRecipes);
            json.append(Format(R"(,"prompts":[{}]}})", prompts));
            const auto table = McpTable::Parse(json);
            if (!table) {
                EXPECT_NE(table.error().find("'prompts'"), String::npos) << table.error().c_str();
            }
            return table.has_value();
        };
        EXPECT_TRUE(parses(complete));
        for (const StringView member : {StringView("name"), StringView("title"), StringView("description"), StringView("argument"), StringView("intro"), StringView("reads")}) {
            // Renaming the member leaves the item with a key the parser never reads
            String item(complete);
            item.replace(item.find(Format("\"{}\":", member)), member.size() + 2, "\"other\"");
            EXPECT_FALSE(parses(item)) << member.data();
        }
        EXPECT_FALSE(parses(Format("{},{}", complete, complete))) << "a duplicate name";
        String noReads(complete);
        const String oneRead = R"([{"topic":"tools","recipe":"undo"}])";
        noReads.replace(noReads.find(oneRead), oneRead.size(), "[]");
        EXPECT_FALSE(parses(noReads)) << "empty reads";
        String missing(complete);
        missing.replace(missing.find("undo"), 4, "redo");
        EXPECT_FALSE(parses(missing)) << "a read that names no recipe";
        String noArgumentName(complete);
        noArgumentName.replace(noArgumentName.find(R"("name":"request")"), String(R"("name":"request")").size(), R"("other":"request")");
        EXPECT_FALSE(parses(noArgumentName));
    }

    TEST_F(McpProtocolTest, HowtoRanksTheTitleAboveTheKeywordsAboveTheTextAndKeepsTheTableOrderOfATie) {
        ASSERT_NO_FATAL_FAILURE(UseHowtoTable());
        _service.Shutdown();

        // The best place of a word counts, not the sum of its places: `undo` is in the title, a keyword and no text of `undo` alone
        EXPECT_EQ(Howto("undo"), (Vector<String>{"undo"}));
        EXPECT_EQ(Howto("reparent"), (Vector<String>{"move_node"}));
        EXPECT_EQ(Howto("steps"), (Vector<String>{"undo"}));
        // Words add up: `undo` 3 + `history` 2 + `steps` 1 + `node` 1 is 7 for `undo`, `node` alone 3 for `move_node` and `paths`
        EXPECT_EQ(Howto("steps history undo node"), (Vector<String>{"undo", "move_node", "paths", "panel", "codes"}));
        // A tie of 3 each: `panel` is in the title of `panel`, `path` in the title of `paths`; the table lists `paths` first
        EXPECT_EQ(Howto("panel path"), (Vector<String>{"paths", "panel"}));
    }

    TEST_F(McpProtocolTest, HowtoAnswersAtMostFiveHitsAndTheNumberThatScored) {
        ASSERT_NO_FATAL_FAILURE(UseHowtoTable());
        int64_t total = 0;
        // Titles of `move_node` and `paths` 3 each, then the text hits 1 each in table order; `select` is the sixth and is cut
        EXPECT_EQ(Howto("node", &total), (Vector<String>{"move_node", "paths", "undo", "panel", "codes"}));
        EXPECT_EQ(total, 6);
    }

    TEST_F(McpProtocolTest, HowtoTakesWordsOfThreeBytesEachOnceAndTheFirstEightAndIgnoresCase) {
        ASSERT_NO_FATAL_FAILURE(UseHowtoTable());
        EXPECT_EQ(Howto("UNDO"), (Vector<String>{"undo"}));
        // `ui` is a keyword of `panel` and is too short to count
        int64_t total = 0;
        EXPECT_EQ(Howto("an undo ui", &total), (Vector<String>{"undo"}));
        EXPECT_EQ(total, 1);
        // A word said twice counts once: counted twice, `node` would put `paths` (3 + 3) above `undo` (`history` 2 + `node` 1 + 1)
        EXPECT_EQ(Howto("history node node"), (Vector<String>{"move_node", "undo", "paths", "panel", "codes"}));
        // The eighth distinct word counts, the ninth does not
        EXPECT_EQ(Howto("qqq www xxx yyy zzz kkk jjj undo"), (Vector<String>{"undo"}));
        EXPECT_TRUE(Howto("qqq www xxx yyy zzz kkk jjj hhh undo", &total).empty());
        EXPECT_EQ(total, 0);
    }

    TEST_F(McpProtocolTest, AHowtoHitSaysWhereToReadAndShowsTheFirstLineOfTheBodyCutAtACharacter) {
        ASSERT_NO_FATAL_FAILURE(UseHowtoTable());
        const ControlReply reply = CallTool("howto", R"({"query":"refusal"})");
        const ControlReply answer(ContentOf(reply, "text"));
        for (const JsonView hit : MemberOf(answer.View(), "hits").Items()) {
            EXPECT_EQ(StringOf(hit, "topic"), "errors");
            EXPECT_EQ(StringOf(hit, "title"), "What a refusal says");
            EXPECT_EQ(StringOf(hit, "read"), "guide(topic=\"errors\", recipe=\"codes\")");
            // The empty line after the heading is passed over; 160 bytes would end in the middle of the two-byte character
            EXPECT_EQ(StringOf(hit, "snippet"), String(159, 'a'));
        }

        const ControlReply second = CallTool("howto", R"({"query":"undo"})");
        const ControlReply secondAnswer(ContentOf(second, "text"));
        for (const JsonView hit : MemberOf(secondAnswer.View(), "hits").Items()) {
            EXPECT_EQ(StringOf(hit, "snippet"), "scene_undo steps back; a node moved earlier comes back.");
        }
    }

    TEST_F(McpProtocolTest, HowtoThatFindsNothingListsTheTopicsAndIsNoError) {
        ASSERT_NO_FATAL_FAILURE(UseHowtoTable());
        const ControlReply reply = CallTool("howto", R"({"query":"zebra"})");
        EXPECT_FALSE(IsToolError(reply));
        const ControlReply answer(ContentOf(reply, "text"));
        EXPECT_EQ(IntOf(answer.View(), "total"), 0);
        EXPECT_TRUE(MemberOf(answer.View(), "hits").IsArray());
        EXPECT_EQ(RawOf(answer.View(), "hits"), "[]");
        Vector<String> topics;
        for (const JsonView topic : MemberOf(answer.View(), "topics").Items()) {
            topics.push_back(String(topic.Text().value_or(StringView())));
        }
        EXPECT_EQ(topics, (Vector<String>{"start", "tools", "content", "errors"}));
        EXPECT_NE(StringOf(answer.View(), "hint").find("guide()"), String::npos);
    }

    TEST_F(McpProtocolTest, HowtoAlsoNamesTheCommandsAndTheTypesOfTheEditorAfterItsHits) {
        ASSERT_NO_FATAL_FAILURE(UseHowtoTable());
        RegisterCommandRows(R"([{"id":"scene.node.add","label":"Add"},{"id":"view.dock","label":"Open the dock editor"}])");
        const ControlReply answer = HowtoAnswer("rcbox node");
        EXPECT_EQ(MembersOf(answer, "hits", "recipe").size(), 5u);
        EXPECT_EQ(IntOf(answer.View(), "total"), 6) << "the number of recipes alone";
        // The palette's second row holds no word of the query
        EXPECT_EQ(MembersOf(answer, "commands", "id"), (Vector<String>{"scene.node.add"}));
        EXPECT_EQ(MembersOf(answer, "commands", "read"), (Vector<String>{R"(editor_commands(id="scene.node.add"))"}));
        const Vector<String> types = MembersOf(answer, "types", "name");
        EXPECT_NE(std::find(types.begin(), types.end(), String("RcBox")), types.end());
        EXPECT_LE(types.size(), 3u);
        for (const String& read : MembersOf(answer, "types", "read")) {
            EXPECT_TRUE(StringView(read).starts_with("describe_type(name=\"")) << read.c_str();
        }
        const StringView text = answer.Text();
        EXPECT_LT(text.find("\"commands\""), text.find("\"hits\""));
        EXPECT_LT(text.find("\"hits\""), text.find("\"total\""));
        EXPECT_LT(text.find("\"total\""), text.find("\"types\""));
        EXPECT_EQ(text.find("\"hint\""), StringView::npos);
    }

    TEST_F(McpProtocolTest, HowtoThatFindsATypeButNoRecipeKeepsNeitherTheHintNorTheTopics) {
        ASSERT_NO_FATAL_FAILURE(UseHowtoTable());
        const ControlReply answer = HowtoAnswer("rcbox");
        EXPECT_EQ(RawOf(answer.View(), "hits"), "[]");
        EXPECT_EQ(IntOf(answer.View(), "total"), 0);
        EXPECT_TRUE(MemberOf(answer.View(), "types").IsArray());
        EXPECT_FALSE(MemberOf(answer.View(), "hint").IsValid());
        EXPECT_FALSE(MemberOf(answer.View(), "topics").IsValid());

        RegisterCommandRows(R"([{"id":"zebra.add","label":"Add"}])");
        const ControlReply byCommand = HowtoAnswer("zebra");
        EXPECT_EQ(MembersOf(byCommand, "commands", "id"), (Vector<String>{"zebra.add"}));
        EXPECT_FALSE(MemberOf(byCommand.View(), "hint").IsValid());
        EXPECT_FALSE(MemberOf(byCommand.View(), "topics").IsValid());
    }

    TEST_F(McpProtocolTest, HowtoWithNoEditorCommandsAnswersTheTypesAlone) {
        ASSERT_NO_FATAL_FAILURE(UseHowtoTable());
        // A Play run has no `editor_commands`: the batch answers `unknown_method` for those calls and goes on
        const ControlReply answer = HowtoAnswer("rcbox undo");
        EXPECT_FALSE(MemberOf(answer.View(), "commands").IsValid());
        EXPECT_EQ(MembersOf(answer, "hits", "recipe"), (Vector<String>{"undo"}));
        const Vector<String> types = MembersOf(answer, "types", "name");
        EXPECT_NE(std::find(types.begin(), types.end(), String("RcBox")), types.end());
    }

    TEST_F(McpProtocolTest, HowtoOfAShutDownEditorIsTheGuidesAnswerAlone) {
        ASSERT_NO_FATAL_FAILURE(UseHowtoTable());
        RegisterCommandRows(R"([{"id":"undo.last","label":"Undo"}])");
        _service.Shutdown();
        const ControlReply answer = HowtoAnswer("undo");
        EXPECT_EQ(MembersOf(answer, "hits", "recipe"), (Vector<String>{"undo"}));
        EXPECT_FALSE(MemberOf(answer.View(), "commands").IsValid());
        EXPECT_FALSE(MemberOf(answer.View(), "types").IsValid());
    }

    TEST_F(McpProtocolTest, HowtoWhoseLivePartTheGuardRefusesIsTheGuidesAnswerAndNoError) {
        ASSERT_NO_FATAL_FAILURE(UseHowtoTable());
        RegisterCommandRows(R"([{"id":"undo.last","label":"Undo"}])");
        bool asked = false;
        const ControlReply answer = HowtoAnswer("undo", [&asked](const McpTool&, FunctionRef<void()>) { asked = true; });
        EXPECT_TRUE(asked);
        EXPECT_EQ(MembersOf(answer, "hits", "recipe"), (Vector<String>{"undo"}));
        EXPECT_FALSE(MemberOf(answer.View(), "commands").IsValid());
    }

    TEST_F(McpProtocolTest, TheLivePartOfHowtoPassesTheGuardAsACallOfTheToolHowto) {
        ASSERT_NO_FATAL_FAILURE(UseHowtoTable());
        RegisterCommandRows(R"([{"id":"undo.last","label":"Undo"}])");
        Vector<String> seen;
        const ControlReply answer = HowtoAnswer("undo", [&seen](const McpTool& tool, FunctionRef<void()> post) {
            seen.push_back(tool.name);
            EXPECT_FALSE(tool.writes);
            post();
        });
        EXPECT_EQ(seen, (Vector<String>{"howto"}));
        EXPECT_EQ(MembersOf(answer, "commands", "id"), (Vector<String>{"undo.last"}));
    }

    TEST_F(McpProtocolTest, HowtoWithoutAUsableQueryIsAnInvalidParamsResult) {
        ASSERT_NO_FATAL_FAILURE(UseHowtoTable());
        for (const StringView arguments : {StringView("{}"), StringView(R"({"query":""})"), StringView(R"({"query":null})"), StringView(R"({"query":5})"), StringView(R"({"query":"to ui a"})")}) {
            const ControlReply reply = CallTool("howto", arguments);
            EXPECT_TRUE(IsToolError(reply)) << arguments.data();
            EXPECT_TRUE(StringView(ContentOf(reply, "text")).starts_with("invalid_params: ")) << arguments.data() << ": " << ContentOf(reply, "text").c_str();
        }
    }

    TEST_F(McpProtocolTest, HowtoFindsTheRecipesOfTheCommittedTable) {
        // The same list is GOLDEN_QUERIES of tools/control/tests/test_recipes.py, which holds the Python answer to it: change both together
        struct Golden {
            StringView query;
            StringView topic;
            StringView recipe;
        };
        const Golden cases[] = {
            {"move a node under another", "tools", "scene_move_node"},
            {"undo", "tools", "undo"},
            {"set a field of a component", "tools", "scene_set"},
            {"press a button of a panel", "panels", "setting-a-field-and-pressing-a-button"},
            {"play the game and take a screenshot", "commands", "playing"},
            {"write a luau script", "tools", "script_write"},
            {"error code not_found", "errors", "codes-of-addresses"},
            {"bind a button to a scene", "bindings", "what-can-be-called"},
            {"3d camera axes", "scene3d", "3d-axes-units-and-the-camera"},
            {"light and shadow 3d", "scene3d", "3d-light-and-shadow"},
            {"turn the camera from a script", "scene3d", "turn-a-3d-camera-from-a-script"},
            {"collision sound", "content", "physics-hits-and-moving-a-body"},
            {"roll a ball", "scripts", "roll-a-ball"},
            {"copy an enemy", "scripts", "many-objects-of-one-kind"},
            {"missing link", "scripts", "a-component-that-knows-no-names"},
            {"third person hero", "scripts", "third-person-hero-the-walk"},
            {"camera stops at walls", "scripts", "third-person-hero-the-camera"},
            {"line of sight", "scripts", "3d-rays-sweeps-and-overlaps-from-a-script"},
            {"raycast from script", "scripts", "3d-rays-sweeps-and-overlaps-from-a-script"},
        };
        ASSERT_FALSE(_table->GetRecipes().empty());
        for (const Golden& golden : cases) {
            const ControlReply reply = CallTool("howto", Format(R"({{"query":"{}"}})", golden.query));
            ASSERT_FALSE(IsToolError(reply)) << golden.query.data();
            const ControlReply answer(ContentOf(reply, "text"));
            bool found = false;
            for (const JsonView hit : MemberOf(answer.View(), "hits").Items()) {
                found = true;
                EXPECT_EQ(StringOf(hit, "topic"), golden.topic) << golden.query.data();
                EXPECT_EQ(StringOf(hit, "recipe"), golden.recipe) << golden.query.data();
                break;
            }
            EXPECT_TRUE(found) << golden.query.data();
        }
    }

    TEST_F(McpProtocolTest, TheCommittedTableOffersTheFivePromptsAndEachCarriesItsRecipesUnderTheBudget) {
        // MAX_MESSAGE_BYTES of tools/control/bagi_native_prompts.py
        constexpr size_t kMessageBudget = 6000;
        const ControlReply listed = Request("prompts/list");
        Vector<String> names;
        for (const JsonView prompt : MemberOf(listed.Result(), "prompts").Items()) {
            names.push_back(StringOf(prompt, "name"));
        }
        EXPECT_EQ(names, (Vector<String>{"change-the-scene", "add-an-object", "check-and-save", "write-a-script", "add-a-model"}));

        for (const McpPrompt& prompt : _table->GetPrompts()) {
            const ControlReply reply = Request("prompts/get", Format(R"({{"name":"{}"}})", prompt.name));
            const String text = StringOf(MemberOf(*MemberOf(reply.Result(), "messages").Items().begin(), "content"), "text");
            EXPECT_LE(text.size(), kMessageBudget) << prompt.name.c_str();
            EXPECT_TRUE(StringView(text).starts_with(prompt.intro)) << prompt.name.c_str();
            for (const McpPromptRead& read : prompt.reads) {
                EXPECT_NE(text.find(Require(_table->FindRecipe(read.topic, read.recipe)).text), String::npos) << prompt.name.c_str() << " lacks " << read.recipe.c_str();
            }
        }
    }

    TEST_F(McpProtocolTest, TheScriptGuideIsAPointerToTheTopicAndTheIndexOfTheApiOrOneTypeAlone) {
        const StringView pointer = _table->GetScriptGuide();
        EXPECT_NE(pointer.find(R"(guide("scripts"))"), StringView::npos);
        EXPECT_EQ(pointer.find('\n'), StringView::npos);
        const String head = "{}\n\n## This app's API\n"_format(_table->GetScriptGuide());
        for (const StringView arguments : {StringView("{}"), StringView(R"({"type":""})"), StringView(R"({"type":null})")}) {
            const String index = ContentOf(CallTool("script_guide", arguments), "text");
            EXPECT_TRUE(StringView(index).starts_with(head)) << arguments.data() << "\n" << index.c_str();
        }

        const ControlReply type = CallTool("script_guide", R"({"type":"TransformComponent"})");
        EXPECT_FALSE(IsToolError(type));
        const String annotation = ContentOf(type, "text");
        EXPECT_NE(annotation.find("---@class TransformComponent : IComponent\n"), String::npos) << annotation.c_str();
        EXPECT_EQ(annotation.find(_table->GetScriptGuide()), String::npos);
    }

    TEST_F(McpProtocolTest, AnUnknownTypeOfTheScriptGuideIsARefusedResultWithItsHint) {
        const ControlReply reply = CallTool("script_guide", R"({"type":"Nothing"})");

        EXPECT_TRUE(IsToolError(reply));
        const String text = ContentOf(reply, "text");
        EXPECT_TRUE(StringView(text).starts_with("unknown_type: there is no type 'Nothing'")) << text.c_str();
        EXPECT_NE(text.find(Require(_table->FindHint("unknown_type"))), String::npos) << text.c_str();
    }

    TEST_F(McpProtocolTest, TheScriptToolsAndTheirTopicAreServed) {
        const ControlReply listed = CallTool("script_list");
        EXPECT_FALSE(IsToolError(listed));
        const ControlReply scripts(ContentOf(listed, "text"));
        EXPECT_TRUE(MemberOf(scripts.View(), "scripts").IsArray()) << scripts.Text().data();

        const String topic = ContentOf(CallTool("guide", R"({"topic":"scripts"})"), "text");
        EXPECT_TRUE(StringView(topic).starts_with("# Scripts of this engine")) << topic.c_str();
    }

    TEST_F(McpProtocolTest, ALayerAboveTheEngineCannotReplaceTheTable) {
        const TestTempFolder project("be_mcp_project");
        MakeDirectory(project.PathOf("assets/mcp"));
        project.Write("assets/mcp/editor.json", "{}");

        FileSystem fileSystem;
        fileSystem.AddContentRoot(Path(BagiContentRoots::kEngine));
        fileSystem.AddContentRoot(Path(StringView(project.PathOf("."))));
        fileSystem.Initialize();

        const auto table = McpTable::LoadEngine(fileSystem);
        ASSERT_TRUE(table.has_value()) << table.error().c_str();
        EXPECT_EQ((*table)->GetTools().size(), _table->GetTools().size());
    }

    TEST_F(McpProtocolTest, AKeyThatAnOlderTableHadIsIgnored) {
        const auto table = McpTable::Parse(R"({"server":"test","instructions":"i","chat":{"instructions":"c","systemPrompt":"p"},"tools":[],"guide":{},"scriptGuide":"","hints":{}})");
        ASSERT_TRUE(table.has_value()) << table.error().c_str();
        EXPECT_EQ((*table)->GetInstructions(), "i");
    }

    TEST_F(McpProtocolTest, ATableThatIsNotWholeIsRefusedWithTheWrongPart) {
        const auto empty = McpTable::Parse("{}");
        ASSERT_FALSE(empty.has_value());
        EXPECT_NE(empty.error().find("server"), String::npos) << empty.error().c_str();
    }

}  // namespace BECore::Tests
