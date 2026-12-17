#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <Common/Printers.h>
#include <Widgets/Todo/TodoContext.h>
#include <Widgets/Todo/TodoStoreJson.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kTime = "12:34:56.789";

        TodoContextInput FullInput() {
            TodoContextInput input;
            input.node = "Scene/Board/Tile";
            input.asset = "sprites/tile.png";
            input.scene = "Level1";
            input.game = "chess";
            input.branch = "todo/x";
            input.commit = "0123456789ab";
            input.screenshot = "/tmp/shot.png";
            input.log = {"line a", "line b"};
            return input;
        }

        /// The context as the store gets it: the entry's body holds it as an object
        bool IsObject(StringView text) {
            JsonTape tape;
            return tape.Parse(text) && JsonView(tape, 0).IsObject();
        }

        String LogText(const Vector<String>& lines) {
            String joined;
            for (const String& line : lines) {
                joined += line;
                joined += '|';
            }
            return joined;
        }

        /// @p inChess puts the line under the category `Chess`; the file name must outlive the history, so it is a literal
        void AddLine(LogHistory& history, LogLevel level, StringView message, bool inChess = false) {
            history.Add(level, message, LogSite{inChess ? "a/src/Modules/Chess/X.cpp" : nullptr, 1}, kTime);
        }

    }  // namespace

    TEST(TodoContextTest, EveryKeyIsWrittenSortedAndCompact) {
        const String text = BuildTodoContext(FullInput());
        EXPECT_EQ(text, "{\"asset\":\"sprites/tile.png\",\"branch\":\"todo/x\",\"commit\":\"0123456789ab\",\"game\":\"chess\","
                        "\"log\":[\"line a\",\"line b\"],\"node\":\"Scene/Board/Tile\",\"scene\":\"Level1\",\"screenshot\":\"/tmp/shot.png\"}");
    }

    TEST(TodoContextTest, AnEmptyKeyAndAnEmptyLogAreLeftOut) {
        TodoContextInput input;
        input.scene = "Level1";
        EXPECT_EQ(BuildTodoContext(input), "{\"scene\":\"Level1\"}");
        EXPECT_EQ(BuildTodoContext(TodoContextInput{}), "{}");
    }

    TEST(TodoContextTest, TheTextIsAnObjectTheEntryKeeps) {
        TodoNewEntry entry;
        entry.id = "e";
        entry.title = "t";
        entry.area = "engine";
        entry.context = BuildTodoContext(FullInput());
        ASSERT_TRUE(IsObject(entry.context));

        const auto back = ParseTodoNewEntry(WriteTodoNewEntry(entry));
        ASSERT_TRUE(back.has_value());
        EXPECT_EQ(back->context, entry.context);
    }

    TEST(TodoContextTest, EveryTextIsCutAtABoundary) {
        TodoContextInput input;
        // Two-byte letters: a cut at the byte limit would land inside one
        String long2;
        for (size_t i = 0; i < kMaxTodoContextTextBytes; ++i) {
            long2 += "\xC3\xA9";
        }
        input.node = long2;
        input.asset = String(kMaxTodoContextTextBytes + 50, 'a');
        const String text = BuildTodoContext(input);
        ASSERT_TRUE(IsObject(text));

        JsonTape tape;
        ASSERT_TRUE(tape.Parse(text));
        String node;
        String asset;
        FindParam(JsonView(tape, 0), "node")->ReadText(node);
        FindParam(JsonView(tape, 0), "asset")->ReadText(asset);
        EXPECT_EQ(node.size(), kMaxTodoContextTextBytes);
        EXPECT_EQ(asset.size(), kMaxTodoContextTextBytes);
        EXPECT_EQ(text.find("\xEF\xBF\xBD"), String::npos) << "a cut character was replaced";
    }

    TEST(TodoContextTest, ALogLineIsCutAndOnlyTheLastLinesStay) {
        TodoContextInput input;
        for (size_t i = 0; i < kMaxTodoContextLogLines + 5; ++i) {
            input.log.push_back(Format("line {}", i));
        }
        input.log.back() = String(kMaxTodoEventTextBytes + 100, 'x');
        const String text = BuildTodoContext(input);

        EXPECT_EQ(text.find("\"line 0\""), String::npos);
        EXPECT_EQ(text.find("\"line 4\""), String::npos);
        EXPECT_NE(text.find("\"line 5\""), String::npos);
        EXPECT_NE(text.find(String(kMaxTodoEventTextBytes, 'x') + "\""), String::npos);
        EXPECT_EQ(text.find(String(kMaxTodoEventTextBytes + 1, 'x')), String::npos);
    }

    TEST(TodoContextTest, WhenTheWholeIsTooBigTheOldestLogLinesGoFirst) {
        TodoContextInput input;
        input.scene = "Level1";
        input.log = {"old-line", "mid-line", "new-line"};
        const String all = BuildTodoContext(input);
        // One byte short of everything: the oldest line goes, the rest stays
        const String lessOne = BuildTodoContext(input, all.size() - 1);
        EXPECT_EQ(lessOne.find("old-line"), String::npos);
        EXPECT_NE(lessOne.find("mid-line"), String::npos);
        EXPECT_NE(lessOne.find("new-line"), String::npos);

        const String noLog = BuildTodoContext(input, 1);
        EXPECT_EQ(noLog, "{\"scene\":\"Level1\"}");
    }

    TEST(TodoContextTest, ControlCharactersBecomeBlanks) {
        TodoContextInput input;
        input.scene = "a\nb\tc\x01"
                      "d\x7F"
                      "e";
        input.log = {"first\r\nsecond"};
        const String text = BuildTodoContext(input);
        EXPECT_EQ(text, "{\"log\":[\"first  second\"],\"scene\":\"a b c d e\"}");
    }

    TEST(TodoContextTest, AQuoteAndABackslashAreEscaped) {
        TodoContextInput input;
        input.node = "a\"b\\c";
        const String text = BuildTodoContext(input);
        EXPECT_EQ(text, "{\"node\":\"a\\\"b\\\\c\"}");
        EXPECT_TRUE(IsObject(text));
    }

    TEST(TodoContextTest, TheLogTailIsTheLastLinesWithoutDebugOldestFirst) {
        LogHistory history(16);
        AddLine(history, LogLevel::Info, "one");
        AddLine(history, LogLevel::Debug, "noise");
        AddLine(history, LogLevel::Warning, "two", true);
        AddLine(history, LogLevel::Error, "three");
        AddLine(history, LogLevel::Debug, "more noise");

        EXPECT_EQ(LogText(FormatTodoLogTail(history, 10)), "12:34:56.789 INFO General: one|12:34:56.789 WARNING Chess: two|12:34:56.789 ERROR General: three|");
        EXPECT_EQ(LogText(FormatTodoLogTail(history, 2)), "12:34:56.789 WARNING Chess: two|12:34:56.789 ERROR General: three|");
        EXPECT_TRUE(FormatTodoLogTail(history, 0).empty());
        EXPECT_TRUE(FormatTodoLogTail(LogHistory(4), 5).empty());
    }

    TEST(TodoContextTest, ALogTailLineIsOneBoundedLine) {
        LogHistory history(4);
        AddLine(history, LogLevel::Info, "multi\nline");
        AddLine(history, LogLevel::Info, String(kMaxTodoEventTextBytes * 2, 'y'));

        const Vector<String> lines = FormatTodoLogTail(history, 5);
        ASSERT_EQ(lines.size(), 2U);
        EXPECT_EQ(lines[0], "12:34:56.789 INFO General: multi line");
        EXPECT_EQ(lines[1].size(), kMaxTodoEventTextBytes);
    }

}  // namespace BECore::Tests
