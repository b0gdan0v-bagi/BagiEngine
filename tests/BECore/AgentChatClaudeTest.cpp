#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Mcp/McpTable.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Widgets/AgentChat/AgentChatClaude.h>
#include <Widgets/AgentChat/AgentChatStream.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kTable = R"json({
            "server": "bagi",
            "instructions": "i",
            "chat": {"instructions": "c", "systemPrompt": "THE PROMPT"},
            "deniedBuiltIns": ["Bash", "Write"],
            "hints": {},
            "guide": {"start": "s"},
            "scriptGuide": "g",
            "tools": [
                {"name": "scene_tree", "description": "d", "inputSchema": {"type": "object"}, "run": "call", "renames": {}, "writes": false, "endsGroup": false},
                {"name": "scene_put", "description": "d", "inputSchema": {"type": "object"}, "run": "call", "renames": {}, "writes": true, "endsGroup": false}
            ]
        })json";

        IntrusivePtr<McpTable> Table() {
            auto table = McpTable::Parse(kTable);
            EXPECT_TRUE(table.has_value()) << (table ? "" : table.error().c_str());
            return table ? *table : IntrusivePtr<McpTable>();
        }

        /// The argument after @p flag; the case fails when the flag is not there
        String Option(const Vector<String>& command, StringView flag) {
            for (size_t i = 0; i + 1 < command.size(); ++i) {
                if (StringView(command[i]) == flag) {
                    return command[i + 1];
                }
            }
            ADD_FAILURE() << "no " << String(flag).c_str();
            return {};
        }

        bool Has(const Vector<String>& command, StringView argument) {
            return std::any_of(command.begin(), command.end(), [argument](const String& each) { return StringView(each) == argument; });
        }

        AgentChatClaudeRun TurnRun(StringView text) {
            AgentChatClaudeRun run;
            run.command = {"claude"};
            run.mcpConfigFile = "/tmp/turn.json";
            run.text = String(text);
            return run;
        }

        /// The events of @p lines, each a line of the stream
        Vector<AgentChatStreamEvent> Feed(AgentChatStreamParser& parser, std::initializer_list<StringView> lines) {
            Vector<AgentChatStreamEvent> events;
            for (const StringView line : lines) {
                parser.Feed(line, events);
            }
            return events;
        }

        /// The events as short texts, to compare a whole stream at once
        Vector<String> Told(const Vector<AgentChatStreamEvent>& events) {
            Vector<String> told;
            for (const AgentChatStreamEvent& event : events) {
                if (const auto* delta = std::get_if<AgentChatTextDelta>(&event)) {
                    told.push_back(Format("text:{}", delta->text));
                } else if (const auto* tool = std::get_if<AgentChatToolCall>(&event)) {
                    const StringView state = tool->state == AgentChatToolState::Running ? "running" : tool->state == AgentChatToolState::Done ? "done" : "failed";
                    told.push_back(Format("{}:{}:{}:{}", state, tool->call, tool->name, tool->summary));
                } else {
                    told.push_back("usage");
                }
            }
            return told;
        }

        AgentChatUsage UsageOf(const Vector<AgentChatStreamEvent>& events) {
            for (const AgentChatStreamEvent& event : events) {
                if (const auto* usage = std::get_if<AgentChatUsage>(&event)) {
                    return *usage;
                }
            }
            ADD_FAILURE() << "no usage";
            return {};
        }

        constexpr StringView kMessageStart = R"json({"type":"stream_event","event":{"type":"message_start","message":{"id":"m1"}}})json";
        constexpr StringView kBlockStart = R"json({"type":"stream_event","event":{"type":"content_block_start","index":0,"content_block":{"type":"text","text":""}}})json";

        String Delta(StringView text) {
            return Format(R"json({{"type":"stream_event","event":{{"type":"content_block_delta","index":0,"delta":{{"type":"text_delta","text":"{}"}}}}}})json", text);
        }

    }  // namespace

    TEST(AgentChatClaudeTest, CommandPinsEveryRestriction) {
        const IntrusivePtr<McpTable> table = Table();
        ASSERT_TRUE(table);
        const Vector<String> command = BuildClaudeProcess(*table, TurnRun("hello")).arguments;

        EXPECT_EQ(command.front(), "claude");
        EXPECT_TRUE(Has(command, "-p"));
        EXPECT_EQ(Option(command, "--output-format"), "stream-json");
        EXPECT_TRUE(Has(command, "--verbose"));
        EXPECT_TRUE(Has(command, "--include-partial-messages"));
        EXPECT_EQ(Option(command, "--mcp-config"), "/tmp/turn.json");
        EXPECT_TRUE(Has(command, "--strict-mcp-config")) << "no server of the person's own joins the agent";
        EXPECT_EQ(Option(command, "--tools"), "") << "no built-in tool";
        EXPECT_EQ(Option(command, "--allowedTools"), "mcp__bagi__scene_tree,mcp__bagi__scene_put");
        EXPECT_EQ(Option(command, "--disallowedTools"), "Bash,Write");
        EXPECT_EQ(Option(command, "--permission-mode"), "dontAsk") << "what is not allowed is denied, never asked";
        EXPECT_EQ(Option(command, "--system-prompt"), "THE PROMPT");
        EXPECT_EQ(Option(command, "--setting-sources"), "") << "no settings, CLAUDE.md or hooks of any folder";
        EXPECT_TRUE(Has(command, "--disable-slash-commands"));
        for (const StringView flag : {"--model", "--max-budget-usd", "--resume"}) {
            EXPECT_FALSE(Has(command, flag)) << String(flag).c_str();
        }
    }

    TEST(AgentChatClaudeTest, ProgramStartsInItsOwnFolderWithNoApiKey) {
        const IntrusivePtr<McpTable> table = Table();
        ASSERT_TRUE(table);
        AgentChatClaudeRun run = TurnRun("hello");
        run.workingDirectory = "/tmp/agent";
        const ChildProcessOptions options = BuildClaudeProcess(*table, run);

        EXPECT_EQ(options.workingDirectory, "/tmp/agent");
        for (const StringView key : {"ANTHROPIC_API_KEY", "ANTHROPIC_AUTH_TOKEN"}) {
            EXPECT_NE(std::find(options.removedVariables.begin(), options.removedVariables.end(), String(key)), options.removedVariables.end()) << String(key).c_str();
        }
    }

    TEST(AgentChatClaudeTest, CommandSendsWhatIsSetAndTheTextLast) {
        const IntrusivePtr<McpTable> table = Table();
        ASSERT_TRUE(table);
        AgentChatClaudeRun run = TurnRun("--version");
        run.command = {"node", "cli.js"};
        run.model = "some-model";
        run.maxBudgetUsd = 1.5;
        run.sessionId = "abc-123";
        const Vector<String> command = BuildClaudeProcess(*table, run).arguments;

        ASSERT_GE(command.size(), 4u);
        EXPECT_EQ(command[0], "node");
        EXPECT_EQ(command[1], "cli.js");
        EXPECT_EQ(Option(command, "--model"), "some-model");
        EXPECT_EQ(Option(command, "--max-budget-usd"), "1.5");
        EXPECT_EQ(Option(command, "--resume"), "abc-123");
        EXPECT_EQ(command[command.size() - 2], "--") << "a message that starts with a dash is still the message";
        EXPECT_EQ(command.back(), "--version");
    }

    TEST(AgentChatClaudeTest, TokenIsInTheConfigFileAndNeverInTheArguments) {
        const IntrusivePtr<McpTable> table = Table();
        ASSERT_TRUE(table);
        const String config = MakeClaudeMcpConfig("bagi", "http://127.0.0.1:8767/mcp", "s3cret-token");
        JsonTape tape;
        ASSERT_TRUE(tape.Parse(config).has_value());
        EXPECT_EQ(JsonView(tape, 0).Raw(), R"json({"mcpServers":{"bagi":{"headers":{"Authorization":"Bearer s3cret-token"},"type":"http","url":"http://127.0.0.1:8767/mcp"}}})json");

        for (const String& argument : BuildClaudeProcess(*table, TurnRun("hello")).arguments) {
            EXPECT_EQ(argument.find("s3cret-token"), String::npos) << argument.c_str();
        }
    }

    TEST(AgentChatClaudeTest, StreamedTextIsNotTakenAgainAndASecondBlockStartsAfterABlankLine) {
        AgentChatStreamParser parser("bagi");
        const String first = Delta("Hel");
        const String second = Delta("lo");
        const String third = Delta("two");
        const Vector<String> told = Told(Feed(parser, {kMessageStart, kBlockStart, first, second, R"json({"type":"assistant","message":{"id":"m1","content":[{"type":"text","text":"Hello"}]}})json",
                                                       kBlockStart, third, R"json({"type":"assistant","message":{"id":"m9","content":[{"type":"text","text":"Whole"}]}})json"}));

        EXPECT_EQ(told, (Vector<String>{"text:Hel", "text:lo", "text:\n\ntwo", "text:\n\nWhole"}));
    }

    TEST(AgentChatClaudeTest, ToolCallRunsThenEndsByItsIdWithThePrefixCut) {
        AgentChatStreamParser parser("bagi");
        const Vector<String> told = Told(Feed(parser, {R"json({"type":"assistant","message":{"id":"m2","content":[{"type":"tool_use","id":"t1","name":"mcp__bagi__scene_tree","input":{"depth": 2}},
                                                                             {"type":"tool_use","id":"t2","name":"Bash","input":{}}]}})json",
                                                       R"json({"type":"user","message":{"content":[{"type":"tool_result","tool_use_id":"t1","content":"tree\n   of nodes "},
                                                               {"type":"tool_result","tool_use_id":"t2","content":"denied","is_error":true}]}})json"}));

        EXPECT_EQ(told, (Vector<String>{"running:t1:scene_tree:{\"depth\":2}", "running:t2:Bash:", "done:t1:scene_tree:tree of nodes", "failed:t2:Bash:denied"}));
        EXPECT_TRUE(parser.HasOutput());
    }

    TEST(AgentChatClaudeTest, PictureOfAResultIsAMarkAndItsDataNeverReachesARow) {
        AgentChatStreamParser parser("bagi");
        const Vector<String> told = Told(Feed(parser, {R"json({"type":"user","message":{"content":[{"type":"tool_result","tool_use_id":"t1","content":[
            {"type":"text","text":"a view"},{"type":"image","source":{"type":"base64","media_type":"image/png","data":"iVBORw0KGgoAAAA"}}]}]}})json"}));

        EXPECT_EQ(told, (Vector<String>{"done:t1:tool:a view [image]"}));
    }

    TEST(AgentChatClaudeTest, LongSummaryIsCutBetweenCharacters) {
        AgentChatStreamParser parser("bagi");
        String content;
        for (int i = 0; i < 200; ++i) {
            content += "\xC3\xA9";
        }
        String line = Format(R"json({{"type":"user","message":{{"content":[{{"type":"tool_result","tool_use_id":"t1","content":"{}"}}]}}}})json", content);
        const Vector<AgentChatStreamEvent> events = Feed(parser, {line});

        ASSERT_EQ(events.size(), 1u);
        const auto* tool = std::get_if<AgentChatToolCall>(&events.front());
        ASSERT_NE(tool, nullptr);
        EXPECT_EQ(tool->summary, content.substr(0, 119 * 2) + "\xE2\x80\xA6");
    }

    TEST(AgentChatClaudeTest, ResultKeepsTheSessionAndReportsTheUsage) {
        AgentChatStreamParser parser("bagi");
        Feed(parser, {R"json({"type":"system","subtype":"init","session_id":"s-0"})json"});
        EXPECT_EQ(parser.GetSessionId(), "s-0");
        EXPECT_FALSE(parser.IsFinished());

        const Vector<AgentChatStreamEvent> events =
            Feed(parser, {R"json({"type":"result","subtype":"success","is_error":false,"result":"x","session_id":"s-1","total_cost_usd":0.5,"usage":{"input_tokens":10,"output_tokens":4}})json"});

        EXPECT_TRUE(parser.IsFinished());
        EXPECT_FALSE(parser.GetError().has_value());
        EXPECT_EQ(parser.GetSessionId(), "s-1");
        const AgentChatUsage usage = UsageOf(events);
        EXPECT_EQ(usage.inputTokens, Optional<uint64_t>(10u));
        EXPECT_EQ(usage.outputTokens, Optional<uint64_t>(4u));
        EXPECT_EQ(usage.costUsd, Optional<double>(0.5));
    }

    TEST(AgentChatClaudeTest, ErrorResultIsTheErrorOfTheRun) {
        const auto errorOf = [](StringView line) {
            AgentChatStreamParser parser("bagi");
            Feed(parser, {line});
            EXPECT_TRUE(parser.IsFinished());
            return parser.GetError().value_or(String("no error"));
        };

        EXPECT_EQ(errorOf(R"json({"type":"result","subtype":"success","is_error":true,"result":"Not logged in"})json"), "Not logged in");
        EXPECT_EQ(errorOf(R"json({"type":"result","subtype":"error_max_turns","is_error":false,"result":"ran out"})json"), "ran out");
        EXPECT_NE(errorOf(R"json({"type":"result","subtype":"error_during_execution","is_error":true})json").find("error_during_execution"), String::npos);
    }

    TEST(AgentChatClaudeTest, OddNumbersOfTheUsageAreLeftOut) {
        AgentChatStreamParser parser("bagi");
        const AgentChatUsage usage = UsageOf(Feed(parser, {R"json({"type":"result","subtype":"success","usage":{"input_tokens":"many","output_tokens":-1},"total_cost_usd":true})json"}));

        EXPECT_TRUE(usage.IsEmpty());
    }

    TEST(AgentChatClaudeTest, UnknownEventsAreIgnoredAndALineThatIsNotJsonIsKept) {
        AgentChatStreamParser parser("bagi");
        const Vector<String> told = Told(Feed(parser, {"not json at all", "[1, 2]", "", R"json({"type":"rate_limit_event","info":{}})json",
                                                       R"json({"type":"stream_event","event":{"type":"ping"}})json", R"json({"type":"stream_event","event":"odd"})json",
                                                       R"json({"type":"assistant","message":{"id":"m1","content":[{"type":"thinking","thinking":"hm"},"odd",{"type":"text","text":"ok"}]}})json",
                                                       R"json({"type":"user","message":{"content":["odd",{"type":"future_block"}]}})json", R"json({"type":"assistant","message":"odd"})json"}));

        EXPECT_EQ(told, (Vector<String>{"text:ok"}));
        EXPECT_EQ(parser.GetStrayText(), "not json at all");
    }

}  // namespace BECore::Tests
