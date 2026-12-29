#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <Common/Printers.h>
#include <Widgets/Todo/TodoStoreJson.h>
#include <Widgets/Todo/TodoText.h>

namespace BECore::Tests {

    namespace {

        // Synthetic shapes of `todo.py --json list --body`, `area list` and `history <id>`
        constexpr StringView kFullEntry = R"({
  "id": "demo-entry", "area": "engine", "areaStopped": true, "title": "A demo entry", "status": "open", "statusDate": "2026-12-01",
  "statusNote": "waits", "statusLine": "open 2026-12-01", "branch": "todo/x/demo-entry", "priority": "high", "summary": "short",
  "version": 7, "updatedAt": "2026-12-02T10:00:00+00:00", "inbox": true, "body": "line one\nline two",
  "tags": ["ui", "web"], "futureKey": {"a": [1, 2]},
  "blockedBy": [{"id": "other", "area": "owner", "status": "open", "title": "Other", "note": ""}, {"title": "no id"}],
  "blocks": [{"id": "later", "area": "engine", "status": "deferred", "title": "Later"}],
  "context": {"node": "/root/Board", "commit": "abc1234"}
})";

        String ListOf(StringView row, size_t count) {
            String text = "[";
            for (size_t i = 0; i < count; ++i) {
                if (i != 0) {
                    text += ",";
                }
                text.append(row.data(), row.size());
            }
            text += "]";
            return text;
        }

        bool IsUtf8Whole(StringView text) {
            size_t position = 0;
            while (position < text.size()) {
                const unsigned char lead = static_cast<unsigned char>(text[position]);
                const size_t length = lead < 0x80 ? 1 : (lead >> 5) == 0x6 ? 2 : (lead >> 4) == 0xE ? 3 : 4;
                if (position + length > text.size()) {
                    return false;
                }
                position += length;
            }
            return true;
        }

    }  // namespace

    TEST(TodoStoreJsonTest, EntryReadsEveryField) {
        const auto entry = ParseTodoEntry(kFullEntry);
        ASSERT_TRUE(entry.has_value());
        EXPECT_EQ(entry->id, "demo-entry");
        EXPECT_EQ(entry->area, "engine");
        EXPECT_TRUE(entry->areaStopped);
        EXPECT_EQ(entry->title, "A demo entry");
        EXPECT_EQ(entry->status, "open");
        EXPECT_EQ(entry->statusNote, "waits");
        EXPECT_EQ(entry->statusDate, "2026-12-01");
        EXPECT_EQ(entry->priority, "high");
        EXPECT_EQ(entry->branch, "todo/x/demo-entry");
        EXPECT_EQ(entry->summary, "short");
        EXPECT_EQ(entry->body, "line one\nline two");
        EXPECT_EQ(entry->version, 7);
        EXPECT_TRUE(entry->inbox);
        EXPECT_EQ(entry->updatedAt, "2026-12-02T10:00:00+00:00");
        ASSERT_EQ(entry->tags.size(), 2U);
        EXPECT_EQ(entry->tags[1], "web");
        ASSERT_EQ(entry->blockedBy.size(), 1U);
        EXPECT_EQ(entry->blockedBy[0].id, "other");
        EXPECT_EQ(entry->blockedBy[0].area, "owner");
        EXPECT_EQ(entry->blockedBy[0].status, "open");
        EXPECT_EQ(entry->blockedBy[0].title, "Other");
        ASSERT_EQ(entry->blocks.size(), 1U);
        EXPECT_EQ(entry->blocks[0].id, "later");
        EXPECT_EQ(entry->context, R"({"commit":"abc1234","node":"/root/Board"})");
    }

    TEST(TodoStoreJsonTest, MinimalEntryHasDefaults) {
        const auto entries = ParseTodoEntries(R"([{"id": "a", "title": "T"}])");
        ASSERT_TRUE(entries.has_value());
        ASSERT_EQ(entries->rows.size(), 1U);
        const TodoEntry& entry = entries->rows[0];
        EXPECT_EQ(entry.id, "a");
        EXPECT_EQ(entry.title, "T");
        EXPECT_TRUE(entry.area.empty());
        EXPECT_TRUE(entry.body.empty());
        EXPECT_TRUE(entry.tags.empty());
        EXPECT_TRUE(entry.context.empty());
        EXPECT_EQ(entry.version, 0);
        EXPECT_FALSE(entry.inbox);
        EXPECT_EQ(entries->dropped, 0U);
        EXPECT_FALSE(entries->capped);
    }

    TEST(TodoStoreJsonTest, NullAndWrongTypesOfOptionalKeysAreDefaults) {
        const auto entry = ParseTodoEntry(R"({"id": "a", "title": "T", "branch": null, "priority": 3, "tags": "ui", "context": null,
            "version": "7", "inbox": "yes", "blockedBy": {}, "body": 5})");
        ASSERT_TRUE(entry.has_value());
        EXPECT_TRUE(entry->branch.empty());
        EXPECT_TRUE(entry->priority.empty());
        EXPECT_TRUE(entry->tags.empty());
        EXPECT_TRUE(entry->context.empty());
        EXPECT_EQ(entry->version, 0);
        EXPECT_FALSE(entry->inbox);
        EXPECT_TRUE(entry->blockedBy.empty());
        EXPECT_TRUE(entry->body.empty());
    }

    TEST(TodoStoreJsonTest, OfTwoEqualKeysTheFirstCounts) {
        const auto entry = ParseTodoEntry(R"({"id": "first", "id": "second", "title": "T"})");
        ASSERT_TRUE(entry.has_value());
        EXPECT_EQ(entry->id, "first");
    }

    TEST(TodoStoreJsonTest, ByteOrderMarkIsSkipped) {
        const auto entries = ParseTodoEntries("\xEF\xBB\xBF[{\"id\": \"a\", \"title\": \"T\"}]");
        ASSERT_TRUE(entries.has_value());
        EXPECT_EQ(entries->rows.size(), 1U);
    }

    TEST(TodoStoreJsonTest, BadRowsAreDroppedAndCounted) {
        const auto entries = ParseTodoEntries(R"([{"id": "a", "title": "A"}, {"id": 5, "title": "B"}, {"id": "c"}, "text", {"id": "", "title": "D"},
            {"id": "e", "title": null}, {"id": "f", "title": "F"}])");
        ASSERT_TRUE(entries.has_value());
        ASSERT_EQ(entries->rows.size(), 2U);
        EXPECT_EQ(entries->rows[0].id, "a");
        EXPECT_EQ(entries->rows[1].id, "f");
        EXPECT_EQ(entries->dropped, 5U);
    }

    TEST(TodoStoreJsonTest, AnswerThatIsNoListIsAnError) {
        EXPECT_FALSE(ParseTodoEntries("not json").has_value());
        EXPECT_FALSE(ParseTodoEntries("").has_value());
        EXPECT_FALSE(ParseTodoEntries(R"({"detail": "x"})").has_value());
        EXPECT_FALSE(ParseTodoAreas("{}").has_value());
        EXPECT_FALSE(ParseTodoEvents("5").has_value());
        EXPECT_FALSE(ParseTodoEntry("[]").has_value());
        EXPECT_FALSE(ParseTodoEntry(R"({"id": "a"})").has_value());
    }

    TEST(TodoStoreJsonTest, ListIsCapped) {
        const String text = ListOf(R"({"id": "a", "title": "T"})", kMaxTodoEntries + 3);
        const auto entries = ParseTodoEntries(text);
        ASSERT_TRUE(entries.has_value());
        EXPECT_EQ(entries->rows.size(), kMaxTodoEntries);
        EXPECT_TRUE(entries->capped);
    }

    TEST(TodoStoreJsonTest, TagsAndLinksAreCapped) {
        String tags = "[";
        String links = "[";
        for (size_t i = 0; i < kMaxTodoTags + kMaxTodoLinks; ++i) {
            tags += Format("{}\"t{}\"", i == 0 ? "" : ",", i);
            links += Format("{}{{\"id\": \"l{}\"}}", i == 0 ? "" : ",", i);
        }
        const auto entry = ParseTodoEntry(Format(R"({{"id": "a", "title": "T", "tags": {}], "blockedBy": {}], "blocks": []}})", tags, links));
        ASSERT_TRUE(entry.has_value());
        EXPECT_EQ(entry->tags.size(), kMaxTodoTags);
        EXPECT_EQ(entry->blockedBy.size(), kMaxTodoLinks);
    }

    TEST(TodoStoreJsonTest, TextIsCutAtACharacterBoundary) {
        // The byte at the limit is the second byte of a two-byte character, so a cut at the limit would split it
        String title = "a";
        for (size_t i = 0; i < kMaxTodoLabelBytes; ++i) {
            title += "\xC3\xA9";
        }
        const auto entry = ParseTodoEntry(Format(R"({{"id": "a", "title": "{}"}})", title));
        ASSERT_TRUE(entry.has_value());
        EXPECT_EQ(entry->title.size(), kMaxTodoLabelBytes - 1);
        EXPECT_TRUE(IsUtf8Whole(entry->title));

        String body(kMaxTodoTextBytes + 10, 'x');
        const auto longBody = ParseTodoEntry(Format(R"({{"id": "a", "title": "T", "body": "{}"}})", body));
        ASSERT_TRUE(longBody.has_value());
        EXPECT_EQ(longBody->body.size(), kMaxTodoTextBytes);
    }

    TEST(TodoStoreJsonTest, ContextTooBigToKeepWholeIsLeftOut) {
        String text(kMaxTodoTextBytes, 'x');
        const auto entry = ParseTodoEntry(Format(R"({{"id": "a", "title": "T", "context": {{"log": "{}"}}}})", text));
        ASSERT_TRUE(entry.has_value());
        EXPECT_TRUE(entry->context.empty());
    }

    TEST(TodoStoreJsonTest, EntryKeepsWhoFiledItAndWhatItsContextIsAbout) {
        const auto entry = ParseTodoEntry(R"({"id": "a", "title": "T", "filedBy": "Some Person", "context": {"node": "/Main/Board", "asset": "assets/x.png", "scene": "Main"}})");
        ASSERT_TRUE(entry.has_value());
        EXPECT_EQ(entry->filedBy, "Some Person");
        EXPECT_EQ(entry->aboutNode, "/Main/Board");
        EXPECT_EQ(entry->aboutAsset, "assets/x.png");
    }

    TEST(TodoStoreJsonTest, WhoFiledItAndTheContextPathsAreEmptyWhenAbsentOrOfAnotherType) {
        for (const StringView row : {R"({"id": "a", "title": "T"})", R"({"id": "a", "title": "T", "filedBy": 5, "context": {"node": 5, "asset": null}})",
                                     R"({"id": "a", "title": "T", "filedBy": null, "context": "/Main/Board"})", R"({"id": "a", "title": "T", "context": [{"node": "x"}]})"}) {
            const auto entry = ParseTodoEntry(row);
            ASSERT_TRUE(entry.has_value()) << String(row);
            EXPECT_TRUE(entry->filedBy.empty()) << String(row);
            EXPECT_TRUE(entry->aboutNode.empty()) << String(row);
            EXPECT_TRUE(entry->aboutAsset.empty()) << String(row);
        }
    }

    TEST(TodoStoreJsonTest, ContextPathsAreCutAndSurviveAContextTooBigToKeep) {
        const auto cut = ParseTodoEntry(Format(R"({{"id": "a", "title": "T", "filedBy": "{}", "context": {{"node": "{}", "asset": "{}"}}}})", String(2000, 'f'), String(5000, 'n'), String(5000, 'a')));
        ASSERT_TRUE(cut.has_value());
        EXPECT_EQ(cut->filedBy.size(), kMaxTodoLabelBytes);
        EXPECT_EQ(cut->aboutNode.size(), kMaxTodoContextPathBytes);
        EXPECT_EQ(cut->aboutAsset.size(), kMaxTodoContextPathBytes);

        const auto big = ParseTodoEntry(Format(R"({{"id": "a", "title": "T", "context": {{"node": "/Main", "log": "{}"}}}})", String(kMaxTodoTextBytes, 'x')));
        ASSERT_TRUE(big.has_value());
        EXPECT_TRUE(big->context.empty());
        EXPECT_EQ(big->aboutNode, "/Main");
    }

    TEST(TodoStoreJsonTest, AreasReadFullAndMinimalRows) {
        const auto areas = ParseTodoAreas(R"([{"id": "engine", "title": "Engine", "stopped": false, "held": true, "stages": [], "vikunja_project": null},
            {"id": "owner"}, {"title": "no id"}])");
        ASSERT_TRUE(areas.has_value());
        ASSERT_EQ(areas->rows.size(), 2U);
        EXPECT_EQ(areas->rows[0].id, "engine");
        EXPECT_EQ(areas->rows[0].title, "Engine");
        EXPECT_FALSE(areas->rows[0].stopped);
        EXPECT_TRUE(areas->rows[0].held);
        EXPECT_EQ(areas->rows[1].id, "owner");
        EXPECT_TRUE(areas->rows[1].title.empty());
        EXPECT_EQ(areas->dropped, 1U);
    }

    TEST(TodoStoreJsonTest, TagsReadTheirNameAndCounts) {
        const auto tags = ParseTodoTags(R"([{"name": "ui", "entries": 12, "live": 3, "futureKey": [1]}, {"name": "web"}, {"name": "odd", "entries": "x", "live": null}])");
        ASSERT_TRUE(tags.has_value());
        ASSERT_EQ(tags->rows.size(), 3U);
        EXPECT_EQ(tags->rows[0].name, "ui");
        EXPECT_EQ(tags->rows[0].entries, 12);
        EXPECT_EQ(tags->rows[0].live, 3);
        EXPECT_EQ(tags->rows[1].entries, 0);
        EXPECT_EQ(tags->rows[2].entries, 0);
        EXPECT_EQ(tags->rows[2].live, 0);
        EXPECT_EQ(tags->dropped, 0U);
    }

    TEST(TodoStoreJsonTest, TagRowsWithoutAUsableNameAreDropped) {
        const auto tags = ParseTodoTags(R"([{"name": "a"}, {"name": 5}, {"name": ""}, {"entries": 1}, "text", {"name": "b"}])");
        ASSERT_TRUE(tags.has_value());
        ASSERT_EQ(tags->rows.size(), 2U);
        EXPECT_EQ(tags->rows[1].name, "b");
        EXPECT_EQ(tags->dropped, 4U);
    }

    TEST(TodoStoreJsonTest, TagAnswerThatIsNoListIsAnErrorAndTheListIsCapped) {
        EXPECT_FALSE(ParseTodoTags(R"({"detail": "x"})").has_value());
        EXPECT_FALSE(ParseTodoTags("nope").has_value());
        const auto tags = ParseTodoTags(ListOf(R"({"name": "t"})", kMaxTodoTagRows + 2));
        ASSERT_TRUE(tags.has_value());
        EXPECT_EQ(tags->rows.size(), kMaxTodoTagRows);
        EXPECT_TRUE(tags->capped);
    }

    TEST(TodoStoreJsonTest, EventsGetATimeAndATextFromTheirData) {
        const auto events = ParseTodoEvents(R"json([
            {"at": "2026-12-15T16:15:43.738359+00:00", "actor": "Bot@host (loop)", "kind": "plan", "plan": "p.md",
             "data": {"kind": "slice", "progress": {"done": 12, "total": 32}, "list": [1]}},
            {"at": "2026-12-15T15:46:12.117377+00:00", "actor": "x", "kind": "update", "plan": null,
             "data": {"new": {"title": "New title", "inbox": true}}},
            {"actor": "x"}])json");
        ASSERT_TRUE(events.has_value());
        ASSERT_EQ(events->rows.size(), 2U);
        EXPECT_EQ(events->rows[0].time, "2026-12-15T16:15:43");
        EXPECT_EQ(events->rows[0].actor, "Bot@host (loop)");
        EXPECT_EQ(events->rows[0].kind, "plan");
        EXPECT_EQ(events->rows[0].text, "plan=p.md, kind=slice, progress.done=12, progress.total=32");
        EXPECT_EQ(events->rows[1].text, "new.title=New title, new.inbox=true");
        EXPECT_EQ(events->dropped, 1U);
    }

    TEST(TodoStoreJsonTest, HistoryLinesHaveNoControlCharacters) {
        const auto events = ParseTodoEvents(R"json([{"at": "t", "actor": "a\nb\u007f", "kind": "up\tdate", "data": {"note": "one\r\ntwo"}}])json");
        ASSERT_TRUE(events.has_value());
        ASSERT_EQ(events->rows.size(), 1U);
        EXPECT_EQ(events->rows[0].actor, "a b ");
        EXPECT_EQ(events->rows[0].kind, "up date");
        EXPECT_EQ(events->rows[0].text, "note=one  two");
    }

    TEST(TodoStoreJsonTest, EventTextIsBounded) {
        const String text = Format(R"([{{"at": "t", "kind": "update", "data": {{"a": "{0}", "b": "{0}", "c": "{0}", "d": "{0}", "e": "{0}"}}}}])", String(200, 'y'));
        const auto events = ParseTodoEvents(text);
        ASSERT_TRUE(events.has_value());
        ASSERT_EQ(events->rows.size(), 1U);
        EXPECT_LE(events->rows[0].text.size(), kMaxTodoEventTextBytes);
        EXPECT_FALSE(events->rows[0].text.empty());
    }

    TEST(TodoStoreJsonTest, RefusalIsTheDetailOnOneLine) {
        EXPECT_EQ(ParseTodoRefusal(R"({"detail": "Not authenticated"})"), "Not authenticated");
        EXPECT_EQ(ParseTodoRefusal(R"({"detail": "  two\nlines\t here  "})"), "two lines  here");
        EXPECT_EQ(ParseTodoRefusal(R"({"detail": [{"loc": ["body", "id"], "msg": "field required"}, {"msg": "bad area"}, 5]})"), "field required; bad area");
        EXPECT_EQ(ParseTodoRefusal("\xEF\xBB\xBF{\"detail\": \"bom\"}"), "bom");
    }

    TEST(TodoStoreJsonTest, RefusalWithNoDetailIsEmpty) {
        EXPECT_TRUE(ParseTodoRefusal("<html>502 Bad Gateway</html>").empty());
        EXPECT_TRUE(ParseTodoRefusal("").empty());
        EXPECT_TRUE(ParseTodoRefusal("{}").empty());
        EXPECT_TRUE(ParseTodoRefusal(R"({"detail": 5})").empty());
        EXPECT_TRUE(ParseTodoRefusal(R"({"detail": "   "})").empty());
        EXPECT_TRUE(ParseTodoRefusal(R"([{"detail": "x"}])").empty());
    }

    TEST(TodoStoreJsonTest, RefusalIsCutAtACharacterBoundary) {
        String detail = "a";
        for (size_t i = 0; i < kMaxTodoRefusalBytes; ++i) {
            detail += "\xC3\xA9";
        }
        const String shown = ParseTodoRefusal(Format(R"({{"detail": "{}"}})", detail));
        EXPECT_LE(shown.size(), kMaxTodoRefusalBytes);
        EXPECT_GT(shown.size(), kMaxTodoRefusalBytes - 4);
        EXPECT_TRUE(IsUtf8Whole(shown));
    }

    TEST(TodoStoreJsonTest, NewEntryWritesOnlyWhatIsSet) {
        TodoNewEntry entry;
        entry.id = "my-entry";
        entry.area = "engine";
        entry.title = "A \"title\"";
        const String text = WriteTodoNewEntry(entry);
        EXPECT_EQ(text, R"({"area":"engine","body":"","id":"my-entry","title":"A \"title\""})");
        EXPECT_EQ(text.find("null"), String::npos);
    }

    TEST(TodoStoreJsonTest, NewEntryRoundTripsThroughTheTape) {
        TodoNewEntry entry;
        entry.id = "my-entry";
        entry.area = "engine";
        entry.title = "T";
        entry.body = "line\nsecond";
        entry.status = "inbox";
        entry.priority = "low";
        entry.inbox = true;
        entry.tags = {"ui"};
        entry.newTags = {"fresh"};
        entry.context = R"({"node": "/a", "branch": "main", "extra": {"b": 1, "a": 2}})";
        const String text = WriteTodoNewEntry(entry);

        JsonTape tape;
        ASSERT_TRUE(tape.Parse(text).has_value());
        const JsonView root(tape, 0);
        ASSERT_TRUE(root.IsObject());
        EXPECT_EQ(root.Find("body")->Raw(), R"("line\nsecond")");
        EXPECT_TRUE(root.Find("inbox")->AsBool().value());
        EXPECT_EQ(root.Find("status")->Raw(), "\"inbox\"");
        EXPECT_EQ(root.Find("priority")->Raw(), "\"low\"");
        EXPECT_EQ(root.Find("tags")->Raw(), R"(["ui"])");
        EXPECT_EQ(root.Find("newTags")->Raw(), R"(["fresh"])");
        const Optional<JsonView> context = root.Find("context");
        ASSERT_TRUE(context.has_value());
        ASSERT_TRUE(context->IsObject());
        EXPECT_EQ(context->Raw(), R"({"branch":"main","extra":{"a":2,"b":1},"node":"/a"})");
        EXPECT_EQ(text.find("null"), String::npos);

        // What the writer made is what the entry reader takes back
        const auto back = ParseTodoEntry(text);
        ASSERT_TRUE(back.has_value());
        EXPECT_EQ(back->id, "my-entry");
        EXPECT_EQ(back->body, "line\nsecond");
        EXPECT_EQ(back->context, context->Raw());
    }

    TEST(TodoStoreJsonTest, NewEntryIsTheIdentityThroughWriteAndParse) {
        TodoNewEntry entry;
        entry.id = "my-entry";
        entry.area = "engine";
        entry.title = "T \xC3\xA9 \"q\"";
        entry.body = "line\nsecond\ttab \xE2\x82\xAC";
        entry.status = "inbox";
        entry.priority = "low";
        entry.inbox = true;
        entry.tags = {"ui", "web"};
        entry.newTags = {"fresh", "other"};
        entry.context = R"({"branch":"main","log":["a","b"],"node":"/a"})";

        const auto back = ParseTodoNewEntry(WriteTodoNewEntry(entry));

        ASSERT_TRUE(back.has_value());
        EXPECT_EQ(back->id, entry.id);
        EXPECT_EQ(back->area, entry.area);
        EXPECT_EQ(back->title, entry.title);
        EXPECT_EQ(back->body, entry.body);
        EXPECT_EQ(back->status, entry.status);
        EXPECT_EQ(back->priority, entry.priority);
        EXPECT_EQ(back->inbox, entry.inbox);
        EXPECT_EQ(back->tags, entry.tags);
        EXPECT_EQ(back->newTags, entry.newTags);
        EXPECT_EQ(back->context, entry.context);

        TodoNewEntry minimal;
        minimal.id = "a";
        minimal.title = "T";
        const auto bare = ParseTodoNewEntry(WriteTodoNewEntry(minimal));
        ASSERT_TRUE(bare.has_value());
        EXPECT_TRUE(bare->body.empty());
        EXPECT_TRUE(bare->context.empty());
        EXPECT_FALSE(bare->inbox);
    }

    TEST(TodoStoreJsonTest, NewEntryParseNeedsAnIdAndATitleAndIgnoresWhatItDoesNotKnow) {
        EXPECT_FALSE(ParseTodoNewEntry(R"({"title": "T"})").has_value());
        EXPECT_FALSE(ParseTodoNewEntry(R"({"id": "a"})").has_value());
        EXPECT_FALSE(ParseTodoNewEntry(R"({"id": "", "title": "T"})").has_value());
        EXPECT_FALSE(ParseTodoNewEntry(R"({"id": "a", "title": ""})").has_value());
        EXPECT_FALSE(ParseTodoNewEntry(R"({"id": 5, "title": "T"})").has_value());
        EXPECT_FALSE(ParseTodoNewEntry("[1]").has_value());
        EXPECT_FALSE(ParseTodoNewEntry("nope").has_value());

        const auto entry = ParseTodoNewEntry(R"({"id": "a", "title": "T", "future": [1], "inbox": "yes", "tags": ["x", 5, ""]})");
        ASSERT_TRUE(entry.has_value());
        EXPECT_FALSE(entry->inbox) << "a wrong type is the default";
        EXPECT_EQ(entry->tags.size(), 1U);
    }

    TEST(TodoStoreJsonTest, NewEntryParseCutsTextsAtTheirCaps) {
        const String body(kMaxTodoTextBytes + 10, 'x');
        const String title(kMaxTodoLabelBytes + 10, 't');
        const auto entry = ParseTodoNewEntry(Format(R"({{"id": "a", "title": "{}", "body": "{}"}})", title, body));
        ASSERT_TRUE(entry.has_value());
        EXPECT_EQ(entry->title.size(), kMaxTodoLabelBytes);
        EXPECT_EQ(entry->body.size(), kMaxTodoTextBytes);
    }

    TEST(TodoStoreJsonTest, NewEntryObjectWritesARefusalBetweenPriorityAndStatus) {
        TodoNewEntry entry;
        entry.id = "a";
        entry.title = "T";
        entry.priority = "low";
        entry.status = "inbox";
        String text;
        JsonWriter writer(text);
        WriteTodoNewEntryObject(writer, entry, "no \"way\"");
        EXPECT_EQ(text, R"({"area":"","body":"","id":"a","priority":"low","refusal":"no \"way\"","status":"inbox","title":"T"})");
        EXPECT_EQ(WriteTodoNewEntry(entry).find("refusal"), String::npos);
    }

    TEST(TodoStoreJsonTest, NewEntryLeavesOutAContextThatIsNoObject) {
        TodoNewEntry entry;
        entry.id = "a";
        entry.area = "engine";
        entry.title = "T";
        for (const StringView context : {StringView("[1]"), StringView("not json"), StringView("5")}) {
            entry.context = context;
            EXPECT_EQ(WriteTodoNewEntry(entry).find("context"), String::npos) << String(context);
        }
    }

}  // namespace BECore::Tests
