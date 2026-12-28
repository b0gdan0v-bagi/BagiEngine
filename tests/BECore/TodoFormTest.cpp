#include <Common/Printers.h>
#include <Widgets/Todo/TodoForm.h>

namespace BECore::Tests {

    namespace {

        String IdOf(StringView title) {
            return MakeTodoEntryId(title, "20260102-1a2b", [](StringView) { return false; });
        }

        TodoNewEntry ValidEntry() {
            TodoNewEntry entry;
            entry.id = "an-entry";
            entry.area = "engine";
            entry.title = "A title";
            return entry;
        }

        Vector<TodoTag> Known(std::initializer_list<StringView> names) {
            Vector<TodoTag> tags;
            for (const StringView name : names) {
                TodoTag tag;
                tag.name = String(name);
                tags.push_back(std::move(tag));
            }
            return tags;
        }

    }  // namespace

    TEST(TodoFormTest, IdIsASlugOfTheTitle) {
        EXPECT_EQ(IdOf("Fix the Board, now!"), "fix-the-board-now");
        EXPECT_EQ(IdOf("  --a__b  "), "a-b");
        EXPECT_EQ(IdOf("v2.0 Release"), "v2-0-release");
    }

    TEST(TodoFormTest, NonAsciiLettersAreSeparatorsAndATitleWithNoneTakesTheCallersSuffix) {
        EXPECT_EQ(IdOf("Ошибка в Board"), "board");
        EXPECT_EQ(IdOf("caf\xC3\xA9 menu"), "caf-menu");
        EXPECT_EQ(IdOf("Ошибка"), "entry-20260102-1a2b");
        EXPECT_EQ(IdOf(""), "entry-20260102-1a2b");
        EXPECT_EQ(IdOf("!!! ???"), "entry-20260102-1a2b");
    }

    TEST(TodoFormTest, IdIsCutAtADashWithinTheLimit) {
        const String words = "alpha bravo charlie delta echo foxtrot golf hotel india juliet";
        const String id = IdOf(words);
        EXPECT_LE(id.size(), kMaxTodoIdBytes);
        EXPECT_EQ(id, "alpha-bravo-charlie-delta-echo-foxtrot-golf");
        EXPECT_NE(id.back(), '-');

        EXPECT_EQ(IdOf(String(kMaxTodoIdBytes + 20, 'x')), String(kMaxTodoIdBytes, 'x'));
        // A word that ends exactly at the limit is kept whole
        const String exact(kMaxTodoIdBytes, 'a');
        EXPECT_EQ(IdOf(exact + " next"), exact);
    }

    TEST(TodoFormTest, ATakenIdGetsTheNextFreeNumber) {
        const Vector<String> taken = {"my-title", "my-title-2"};
        const auto isTaken = [&taken](StringView id) {
            for (const String& item : taken) {
                if (item == id) {
                    return true;
                }
            }
            return false;
        };
        EXPECT_EQ(MakeTodoEntryId("My title", {}, isTaken), "my-title-3");
        EXPECT_EQ(MakeTodoEntryId("Other", {}, isTaken), "other");
    }

    TEST(TodoFormTest, ASuffixStaysWithinTheLimit) {
        const String longId(kMaxTodoIdBytes, 'x');
        const auto isTaken = [&longId](StringView id) { return id == longId; };
        const String id = MakeTodoEntryId(longId, {}, isTaken);
        EXPECT_EQ(id.size(), kMaxTodoIdBytes);
        EXPECT_TRUE(StringView(id).ends_with("-2")) << id;
    }

    TEST(TodoFormTest, AStoreThatTakesEveryIdDoesNotLoopForever) {
        const String id = MakeTodoEntryId("a", {}, [](StringView) { return true; });
        EXPECT_TRUE(StringView(id).starts_with("a-")) << id;
    }

    TEST(TodoFormTest, TagTextIsTrimmedLowerCasedAndDeduplicated) {
        const Vector<String> tags = SplitTodoTagText(" UI , web,,  , ui,Fix Me ,WEB");
        ASSERT_EQ(tags.size(), 3U);
        EXPECT_EQ(tags[0], "ui");
        EXPECT_EQ(tags[1], "web");
        EXPECT_EQ(tags[2], "fix me");
        EXPECT_TRUE(SplitTodoTagText("").empty());
        EXPECT_TRUE(SplitTodoTagText(" , ,").empty());
    }

    TEST(TodoFormTest, TagTextIsBounded) {
        String text;
        for (size_t i = 0; i < kMaxTodoTags + 5; ++i) {
            text += Format("t{},", i);
        }
        EXPECT_EQ(SplitTodoTagText(text).size(), kMaxTodoTags);

        const Vector<String> cut = SplitTodoTagText(String(kMaxTodoLabelBytes + 40, 'a'));
        ASSERT_EQ(cut.size(), 1U);
        EXPECT_EQ(cut[0].size(), kMaxTodoLabelBytes);
    }

    TEST(TodoFormTest, ATagTheStoreHasIsATagAndAnotherIsNew) {
        const TodoTagSplit split = ClassifyTodoTags({"ui", "fresh", "web", "ui"}, Known({"web", "UI", "other"}));
        ASSERT_EQ(split.tags.size(), 2U);
        EXPECT_EQ(split.tags[0], "UI") << "the store's spelling";
        EXPECT_EQ(split.tags[1], "web");
        ASSERT_EQ(split.newTags.size(), 1U);
        EXPECT_EQ(split.newTags[0], "fresh");

        const TodoTagSplit none = ClassifyTodoTags({"x"}, {});
        EXPECT_TRUE(none.tags.empty());
        EXPECT_EQ(none.newTags.size(), 1U);
    }

    TEST(TodoFormTest, TheDefaultAreaIsTheGamesThenEngineThenTheFirstOpenOne) {
        const auto area = [](StringView id, bool stopped = false) {
            TodoArea result;
            result.id = String(id);
            result.stopped = stopped;
            return result;
        };
        EXPECT_EQ(ChooseDefaultArea({area("owner"), area("Chess"), area("engine")}, "chess"), "Chess");
        EXPECT_EQ(ChooseDefaultArea({area("owner"), area("chess", true), area("engine")}, "chess"), "engine") << "a stopped area is no default";
        EXPECT_EQ(ChooseDefaultArea({area("owner"), area("engine")}, ""), "engine");
        EXPECT_EQ(ChooseDefaultArea({area("old", true), area("owner")}, "game"), "owner");
        EXPECT_EQ(ChooseDefaultArea({area("old", true)}, "game"), "old");
        EXPECT_TRUE(ChooseDefaultArea({}, "game").empty());
    }

    TEST(TodoFormTest, AGoodEntryHasNoComplaint) {
        EXPECT_TRUE(CheckTodoNewEntry(ValidEntry()).empty());
    }

    TEST(TodoFormTest, EachMissingPartHasASentence) {
        TodoNewEntry entry = ValidEntry();
        entry.title = "  \t";
        EXPECT_FALSE(CheckTodoNewEntry(entry).empty());

        entry = ValidEntry();
        entry.title = String(kMaxTodoLabelBytes + 1, 'a');
        EXPECT_FALSE(CheckTodoNewEntry(entry).empty());
        entry.title = String(kMaxTodoLabelBytes, 'a');
        EXPECT_TRUE(CheckTodoNewEntry(entry).empty());

        entry = ValidEntry();
        entry.body = String(kMaxTodoTextBytes + 1, 'a');
        EXPECT_FALSE(CheckTodoNewEntry(entry).empty());
        entry.body = String(kMaxTodoTextBytes, 'a');
        EXPECT_TRUE(CheckTodoNewEntry(entry).empty());

        entry = ValidEntry();
        entry.area.clear();
        EXPECT_FALSE(CheckTodoNewEntry(entry).empty());
    }

    TEST(TodoFormTest, ASentenceNeverQuotesTheText) {
        TodoNewEntry entry = ValidEntry();
        entry.title = String(kMaxTodoLabelBytes + 1, 'q');
        EXPECT_EQ(CheckTodoNewEntry(entry).find("qqqq"), String::npos);
    }

}  // namespace BECore::Tests
