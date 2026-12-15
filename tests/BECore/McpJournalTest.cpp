// The journal of an agent's calls: the pure readers of a message and a response, and the file and its limits in a temp folder.

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/File/File.h>
#include <BECore/Logger/LogHistory.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <RemoteControl/McpJournal.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// The names of the journal files of @p folder, sorted
        Vector<String> JournalFiles(const String& folder) {
            Vector<String> names;
            const auto walked = WalkDirectory(folder, WalkMode::Folder, [&names](StringView name, FileKind) {
                names.emplace_back(name.data(), name.size());
                return true;
            });
            EXPECT_TRUE(walked.has_value());
            std::sort(names.begin(), names.end());
            return names;
        }

        /// The lines of the only file of @p folder
        Vector<String> OnlyFileLines(const String& folder) {
            const Vector<String> names = JournalFiles(folder);
            EXPECT_EQ(names.size(), 1u);
            Vector<String> lines;
            if (names.empty()) {
                return lines;
            }
            const String content = ReadTextFile(Format("{}/{}", folder, names.front())).value_or("");
            StringView text = content;
            while (!text.empty()) {
                const size_t end = text.find('\n');
                lines.emplace_back(text.substr(0, end));
                text.remove_prefix(end == StringView::npos ? text.size() : end + 1);
            }
            return lines;
        }

        McpCallRecord Call(StringView text = "done") {
            return McpCallRecord{.client = "agent-1", .tool = "poke", .params = R"({"a":1})", .ok = true, .text = text, .durationMs = 7};
        }

        constexpr StringView kResult = R"({"jsonrpc":"2.0","id":1,"result":{"content":[{"type":"text","text":"hello"}]}})";

    }  // namespace

    TEST(McpJournalReadersTest, AToolCallGivesItsNameAndRawArguments) {
        const auto call = ReadMcpToolCall(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"poke","arguments":{"a": [1, 2]}}})");

        ASSERT_TRUE(call.has_value());
        EXPECT_EQ(call->name, "poke");
        EXPECT_EQ(call->arguments, R"({"a": [1, 2]})");
    }

    TEST(McpJournalReadersTest, ACallWithNoArgumentsHasNone) {
        const auto call = ReadMcpToolCall(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"poke"}})");

        ASSERT_TRUE(call.has_value());
        EXPECT_TRUE(call->arguments.empty());
    }

    TEST(McpJournalReadersTest, AnyOtherMessageIsNoCall) {
        EXPECT_FALSE(ReadMcpToolCall(R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})").has_value());
        EXPECT_FALSE(ReadMcpToolCall(R"({"jsonrpc":"2.0","method":"notifications/initialized"})").has_value());
        EXPECT_FALSE(ReadMcpToolCall(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{}})").has_value());
        EXPECT_FALSE(ReadMcpToolCall("not json").has_value());
    }

    TEST(McpJournalReadersTest, AResultIsOkWithItsFirstText) {
        const McpOutcome outcome = ReadMcpOutcome(kResult);

        EXPECT_TRUE(outcome.ok);
        EXPECT_EQ(outcome.text, "hello");
    }

    TEST(McpJournalReadersTest, AToolErrorIsAFailureWithItsText) {
        const McpOutcome outcome = ReadMcpOutcome(R"({"jsonrpc":"2.0","id":1,"result":{"content":[{"type":"text","text":"bad_request: no"}],"isError":true}})");

        EXPECT_FALSE(outcome.ok);
        EXPECT_EQ(outcome.text, "bad_request: no");
    }

    TEST(McpJournalReadersTest, AJsonRpcErrorIsAFailureWithItsMessage) {
        const McpOutcome outcome = ReadMcpOutcome(R"({"jsonrpc":"2.0","id":1,"error":{"code":-32602,"message":"bad params"}})");

        EXPECT_FALSE(outcome.ok);
        EXPECT_EQ(outcome.text, "bad params");
    }

    TEST(McpJournalReadersTest, TextThatIsNoResponseIsAFailure) {
        EXPECT_FALSE(ReadMcpOutcome("").ok);
        EXPECT_FALSE(ReadMcpOutcome(R"({"jsonrpc":"2.0","id":1})").ok);
    }

    TEST(McpJournalTest, ACallIsOneParsedLine) {
        TestTempFolder folder("mcp_journal");
        McpJournal journal({.folder = folder.PathOf("journal")});

        journal.Record(Call());

        const Vector<String> lines = OnlyFileLines(folder.PathOf("journal"));
        ASSERT_EQ(lines.size(), 1u);
        JsonTape tape;
        ASSERT_TRUE(tape.Parse(lines[0]).has_value()) << lines[0].c_str();
        const JsonView root(tape, 0);
        EXPECT_EQ(GetParamString(root, "client").value_or(""), "agent-1");
        EXPECT_EQ(GetParamString(root, "tool").value_or(""), "poke");
        EXPECT_EQ(GetParamString(root, "result").value_or(""), "done");
        EXPECT_EQ(GetParamBool(root, "ok"), Optional<bool>(true));
        EXPECT_EQ(GetParamInt(root, "ms"), Optional<int64_t>(7));
        EXPECT_TRUE(FindParam(root, "t").has_value());
        const auto params = FindParam(root, "params");
        ASSERT_TRUE(params.has_value());
        EXPECT_EQ(params->Raw(), R"({"a":1})");
    }

    TEST(McpJournalTest, AFailedCallHasAnErrorInsteadOfAResult) {
        TestTempFolder folder("mcp_journal");
        McpJournal journal({.folder = folder.PathOf("journal")});
        McpCallRecord call = Call("nope");
        call.ok = false;

        journal.Record(call);

        JsonTape tape;
        const Vector<String> lines = OnlyFileLines(folder.PathOf("journal"));
        ASSERT_EQ(lines.size(), 1u);
        ASSERT_TRUE(tape.Parse(lines[0]).has_value()) << lines[0].c_str();
        const JsonView root(tape, 0);
        EXPECT_EQ(GetParamBool(root, "ok"), Optional<bool>(false));
        EXPECT_EQ(GetParamString(root, "error").value_or(""), "nope");
        EXPECT_FALSE(FindParam(root, "result").has_value());
    }

    TEST(McpJournalTest, ALongResultAndLongParamsAreCutAtACharacter) {
        TestTempFolder folder("mcp_journal");
        McpJournal journal({.folder = folder.PathOf("journal")});
        // Two-byte letters: an odd limit would cut one in half
        String result;
        String params = "\"";
        for (size_t i = 0; i < McpJournal::kMaxResultBytes; ++i) {
            result += "\xC3\xA9";
        }
        for (size_t i = 0; i < McpJournal::kMaxParamsBytes; ++i) {
            params += "\xC3\xA9";
        }
        params += "\"";
        McpCallRecord call = Call(result);
        call.params = params;

        journal.Record(call);

        JsonTape tape;
        const Vector<String> lines = OnlyFileLines(folder.PathOf("journal"));
        ASSERT_EQ(lines.size(), 1u);
        ASSERT_TRUE(tape.Parse(lines[0]).has_value()) << lines[0].c_str();
        const JsonView root(tape, 0);
        const String cutResult = GetParamString(root, "result").value_or("");
        const String cutParams = GetParamString(root, "params").value_or("");
        EXPECT_EQ(cutResult.size(), McpJournal::kMaxResultBytes);
        // The quote in front of the letters makes the limit fall in the middle of one
        EXPECT_EQ(cutParams.size(), McpJournal::kMaxParamsBytes - 1);
        EXPECT_EQ(cutResult.substr(0, 2), "\xC3\xA9");
        EXPECT_EQ(GetParamBool(root, "paramsCut"), Optional<bool>(true));
    }

    TEST(McpJournalTest, ParamsWrittenOnSeveralLinesStayOneLine) {
        TestTempFolder folder("mcp_journal");
        McpJournal journal({.folder = folder.PathOf("journal")});
        McpCallRecord call = Call();
        call.params = "{\n  \"a\": 1\r\n}";

        journal.Record(call);

        EXPECT_EQ(OnlyFileLines(folder.PathOf("journal")).size(), 1u);
    }

    TEST(McpJournalTest, OnlyTheNewestFilesStay) {
        TestTempFolder folder("mcp_journal");
        for (const char* name : {"journal/mcp-20200101-000001.jsonl", "journal/mcp-20200101-000002.jsonl", "journal/mcp-20200101-000003.jsonl", "journal/other.txt"}) {
            folder.Write(name, "{}\n");
        }
        McpJournal journal({.folder = folder.PathOf("journal"), .maxFiles = 3});

        journal.Record(Call());

        const Vector<String> names = JournalFiles(folder.PathOf("journal"));
        ASSERT_EQ(names.size(), 4u);
        EXPECT_EQ(names[0], "mcp-20200101-000002.jsonl");
        EXPECT_EQ(names[1], "mcp-20200101-000003.jsonl");
        EXPECT_TRUE(StringView(names[2]).starts_with("mcp-2"));
        EXPECT_EQ(names[3], "other.txt");
    }

    TEST(McpJournalTest, TheSizeCapEndsTheFileWithOneTruncatedLine) {
        TestTempFolder folder("mcp_journal");
        McpJournal journal({.folder = folder.PathOf("journal"), .maxFileBytes = 400});

        for (int i = 0; i < 20; ++i) {
            journal.Record(Call());
        }

        const Vector<String> lines = OnlyFileLines(folder.PathOf("journal"));
        ASSERT_GE(lines.size(), 2u);
        EXPECT_EQ(lines.back(), R"({"truncated":true})");
        size_t truncated = 0;
        for (const String& line : lines) {
            truncated += line == R"({"truncated":true})" ? 1 : 0;
        }
        EXPECT_EQ(truncated, 1u);
        EXPECT_LT(lines.size(), 20u);
    }

    TEST(McpJournalTest, AnEmptyFolderWritesNoFile) {
        TestTempFolder folder("mcp_journal");
        McpJournal journal({});

        journal.Record(Call());

        EXPECT_TRUE(JournalFiles(folder.PathOf("")).empty());
    }

#ifndef _WIN32
    TEST(McpJournalTest, TheFileIsForTheUserAlone) {
        TestTempFolder folder("mcp_journal");
        McpJournal journal({.folder = folder.PathOf("journal")});

        journal.Record(Call());

        const Vector<String> names = JournalFiles(folder.PathOf("journal"));
        ASSERT_EQ(names.size(), 1u);
        EXPECT_TRUE(IsPrivateFile(Format("{}/{}", folder.PathOf("journal"), names.front())));
    }
#endif

    TEST(McpJournalTest, TheLoggerLinesAreOfTheCategoryAgent) {
        LogHistory history(4);

        history.Add(LogLevel::Info, "[agent-1] poke ok 7 ms: done", kMcpJournalSite, "12:00:00.000");

        ASSERT_EQ(history.Size(), 1u);
        EXPECT_EQ(history.GetCategoryName(history.At(0).category), "Agent");
    }

}  // namespace BECore::Tests
