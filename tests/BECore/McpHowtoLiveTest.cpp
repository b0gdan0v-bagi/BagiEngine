// What `howto` asks the editor and keeps of the answer: pure over the request text and fixed reply texts.

#include <BECore/Mcp/McpHowtoLive.h>
#include <Common/ControlTestSupport.h>
#include <Common/JsonDoc.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// The reply of the control service to the batch, with @p results as the entries of `results`
        String Reply(StringView results) {
            return Format(R"({{"id":1,"ok":true,"result":{{"results":[{}]}}}})", results);
        }

        String Commands(StringView rows) {
            return Format(R"({{"ok":true,"result":{{"rows":[{}]}}}})", rows);
        }

        String Types(StringView rows) {
            return Format(R"({{"ok":true,"result":{{"total":1,"types":[{}]}}}})", rows);
        }

        String CommandRow(StringView id, StringView label) {
            return Format(R"({{"id":"{}","label":"{}"}})", id, label);
        }

        String TypeRow(StringView name, StringView match = "name", StringView field = {}) {
            return field.empty() ? Format(R"({{"match":"{}","name":"{}"}})", match, name) : Format(R"({{"field":"{}","match":"{}","name":"{}"}})", field, match, name);
        }

        constexpr StringView kFailed = R"({"ok":false,"error":{"code":"unknown_method","message":"no"}})";

        Vector<String> CommandIds(const McpHowtoLive& live) {
            Vector<String> ids;
            for (const McpHowtoCommand& command : live.commands) {
                ids.push_back(command.id);
            }
            return ids;
        }

        Vector<String> TypeNames(const McpHowtoLive& live) {
            Vector<String> names;
            for (const McpHowtoType& type : live.types) {
                names.push_back(type.name);
            }
            return names;
        }

    }  // namespace

    TEST(McpHowtoLiveTest, TheRequestIsOneBatchThatGoesOnAfterAFailedCall) {
        const JsonDoc request(MakeHowtoLiveRequest({"node", "move"}));
        ASSERT_TRUE(request.IsParsed());
        EXPECT_EQ(StringOf(request.Root(), "method"), "batch");
        const JsonView params = MemberOf(request.Root(), "params");
        EXPECT_EQ(BoolOf(params, "continueOnError"), true);
        const JsonView calls = MemberOf(params, "calls");
        ASSERT_EQ(calls.Size(), 4u);
        const StringView methods[] = {"editor_commands", "list_types", "editor_commands", "list_types"};
        const StringView queries[] = {"node", "node", "move", "move"};
        for (size_t index = 0; index < 4; ++index) {
            const JsonView call = ItemAt(calls, index);
            EXPECT_EQ(StringOf(call, "method"), methods[index]);
            EXPECT_EQ(StringOf(MemberOf(call, "params"), "query"), queries[index]);
        }
        EXPECT_EQ(IntOf(MemberOf(ItemAt(calls, 1), "params"), "limit"), 5);
        EXPECT_FALSE(MemberOf(MemberOf(ItemAt(calls, 0), "params"), "limit").IsValid());
    }

    TEST(McpHowtoLiveTest, OnlyTheFirstThreeWordsAreAskedAndALongWordIsLeftOutOfListTypes) {
        EXPECT_EQ(MemberOf(MemberOf(JsonDoc(MakeHowtoLiveRequest({"aaa", "bbb", "ccc", "ddd"})).Root(), "params"), "calls").Size(), 6u);

        const String longWord(65, 'x');
        const JsonDoc request(MakeHowtoLiveRequest({longWord, "node"}));
        const JsonView calls = MemberOf(MemberOf(request.Root(), "params"), "calls");
        ASSERT_EQ(calls.Size(), 3u);
        EXPECT_EQ(StringOf(ItemAt(calls, 0), "method"), "editor_commands");
        EXPECT_EQ(StringOf(ItemAt(calls, 1), "method"), "editor_commands");
        EXPECT_EQ(StringOf(ItemAt(calls, 2), "method"), "list_types");

        // The reader walks the same layout: the entry of `node`'s types is the third
        const String reply = Reply(Format("{},{},{}", Commands(""), Commands(""), Types(TypeRow("Node"))));
        EXPECT_EQ(TypeNames(ReadHowtoLive(reply, {longWord, "node"})), (Vector<String>{"Node"}));
    }

    TEST(McpHowtoLiveTest, RowsSeenByTwoWordsRankAboveRowsSeenByOneAndTiesKeepTheFirstAppearance) {
        const String reply = Reply(Format("{},{},{},{}", Commands(Format("{},{}", CommandRow("a.first", "node one"), CommandRow("a.second", "node and move"))),
                                          Types(Format("{},{}", TypeRow("Alpha"), TypeRow("Beta"))), Commands(Format("{},{}", CommandRow("b.only", "move"), CommandRow("a.second", "node and move"))),
                                          Types(Format("{},{}", TypeRow("Gamma"), TypeRow("Beta")))));
        const McpHowtoLive live = ReadHowtoLive(reply, {"node", "move"});
        // `a.second` is held by both words, then `a.first` and `b.only` once each in the order they appeared
        EXPECT_EQ(CommandIds(live), (Vector<String>{"a.second", "a.first", "b.only"}));
        EXPECT_EQ(TypeNames(live), (Vector<String>{"Beta", "Alpha", "Gamma"}));
    }

    TEST(McpHowtoLiveTest, ACommandThatHoldsNoWordIsDroppedWhateverThePaletteSaid) {
        // The palette's filter takes any subsequence: "node" is one of "Open the dock editor", which holds no such word
        const String reply = Reply(Commands(Format("{},{},{}", CommandRow("scene.node", "Add"), CommandRow("view.dock", "Open the dock editor"), CommandRow("file.open", "OPEN NODE"))));
        EXPECT_EQ(CommandIds(ReadHowtoLive(reply, {"node"})), (Vector<String>{"scene.node", "file.open"}));
    }

    TEST(McpHowtoLiveTest, AtMostThreeOfEachKindAreKept) {
        String commands;
        String types;
        for (const StringView name : {"a", "b", "c", "d", "e"}) {
            commands.append(commands.empty() ? "" : ",");
            commands.append(CommandRow(Format("node.{}", name), "x"));
            types.append(types.empty() ? "" : ",");
            types.append(TypeRow(Format("Node{}", name)));
        }
        const McpHowtoLive live = ReadHowtoLive(Reply(Format("{},{}", Commands(commands), Types(types))), {"node"});
        EXPECT_EQ(live.commands.size(), 3u);
        EXPECT_EQ(live.types.size(), 3u);
    }

    TEST(McpHowtoLiveTest, ACallThatFailedOrASpoiledReplyGivesFewerRowsAndNoFailure) {
        const Vector<String> words{"node", "move"};
        // The failed `editor_commands` of a Game run leaves the types of the same word
        EXPECT_EQ(TypeNames(ReadHowtoLive(Reply(Format("{},{}", kFailed, Types(TypeRow("Node")))), words)), (Vector<String>{"Node"}));
        EXPECT_TRUE(CommandIds(ReadHowtoLive(Reply(Format("{},{}", kFailed, Types(TypeRow("Node")))), words)).empty());

        const String spoiled[] = {
            "",
            "not json",
            R"({"id":1,"ok":false,"error":{"code":"shutting_down","message":"x"}})",
            R"({"id":1,"ok":true,"result":{}})",
            R"({"id":1,"ok":true,"result":{"results":5}})",
            Reply(R"({"ok":true,"result":{}},{"ok":true,"result":{"types":7}},"x",null)"),
            Reply(Commands(R"(5,{"label":"no id"},{"id":""})")),
        };
        for (const String& reply : spoiled) {
            const McpHowtoLive live = ReadHowtoLive(reply, words);
            EXPECT_TRUE(live.commands.empty()) << reply.c_str();
            EXPECT_TRUE(live.types.empty()) << reply.c_str();
        }
    }

    TEST(McpHowtoLiveTest, EachRowSaysHowToReadItAndAHelpMatchAsksForTheHelp) {
        const String reply =
            Reply(Format("{},{}", Commands(CommandRow("scene.node", "Add")), Types(Format("{},{},{}", TypeRow("Tween"), TypeRow("Fade", "field", "alpha"), TypeRow("Ease", "help", "curve")))));
        const McpHowtoLive live = ReadHowtoLive(reply, {"node"});
        ASSERT_EQ(live.commands.size(), 1u);
        EXPECT_EQ(live.commands[0].read, R"(editor_commands(id="scene.node"))");
        EXPECT_EQ(live.commands[0].label, "Add");
        ASSERT_EQ(live.types.size(), 3u);
        EXPECT_EQ(live.types[0].read, R"(describe_type(name="Tween"))");
        EXPECT_EQ(live.types[1].field, "alpha");
        EXPECT_EQ(live.types[1].match, "field");
        EXPECT_EQ(live.types[1].read, R"(describe_type(name="Fade"))");
        EXPECT_EQ(live.types[2].match, "help");
        EXPECT_EQ(live.types[2].read, R"(describe_type(name="Ease", fields=["help"]))");
    }

}  // namespace BECore::Tests
