#include <Common/Printers.h>
#include <Widgets/Todo/TodoEntryFilter.h>

namespace BECore::Tests {

    namespace {

        TodoEntry MakeEntry(StringView id, StringView title, StringView area = "engine", StringView status = "open") {
            TodoEntry entry;
            entry.id = String(id);
            entry.title = String(title);
            entry.area = String(area);
            entry.status = String(status);
            return entry;
        }

        /// A small list in which each filter has something to find and something to leave out
        Vector<TodoEntry> MakeList() {
            Vector<TodoEntry> list;
            TodoEntry board = MakeEntry("board-fix", "Fix the Board", "engine", "open");
            board.filedBy = "Some Person";
            board.tags = {"ui", "web"};
            board.aboutNode = "/Main/Board";
            list.push_back(board);

            TodoEntry sound = MakeEntry("sound-mix", "Mix the sound", "chess", "in progress");
            sound.inbox = true;
            sound.filedBy = "engine@host";
            sound.summary = "Quieter music";
            sound.statusNote = "waiting for the artist";
            sound.body = "The Menu theme is too LOUD";
            sound.tags = {"audio"};
            sound.aboutAsset = "assets/menu.ogg";
            list.push_back(sound);

            TodoEntry review = MakeEntry("ui-polish", "Polish the menu", "engine", "review");
            review.tags = {"ui"};
            review.aboutNode = "/Main/Menu";
            review.aboutAsset = "assets/menu.ogg";
            list.push_back(review);

            list.push_back(MakeEntry("later", "Later", "owner", "deferred"));
            return list;
        }

        Vector<uint32_t> Filtered(const TodoEntryQuery& query, const TodoEntryFocus& focus = {}) {
            return FilterTodoEntries(MakeList(), query, focus);
        }

        using Rows = Vector<uint32_t>;

    }  // namespace

    TEST(TodoEntryFilterTest, AnEmptyQueryKeepsEveryEntryInTheStoresOrder) {
        EXPECT_EQ(Filtered({}), (Rows{0, 1, 2, 3}));
        EXPECT_TRUE(FilterTodoEntries({}, {}, {}).empty());
    }

    TEST(TodoEntryFilterTest, StatusChoicesAreTheFixedItemsInOrder) {
        const Vector<String> items = TodoStatusChoices();
        ASSERT_EQ(items.size(), 6U);
        EXPECT_EQ(items[0], kTodoStatusAny);
        EXPECT_EQ(items[1], kTodoStatusInbox);
        EXPECT_EQ(items[5], kTodoStatusDeferred);
    }

    TEST(TodoEntryFilterTest, EachStatusChoiceFindsItsEntries) {
        const auto with = [](StringView choice) {
            TodoEntryQuery query;
            query.status = String(choice);
            return Filtered(query);
        };
        EXPECT_EQ(with(kTodoStatusAny), (Rows{0, 1, 2, 3}));
        EXPECT_EQ(with(kTodoStatusInbox), (Rows{1})) << "the inbox flag, whatever the status";
        EXPECT_EQ(with(kTodoStatusOpen), (Rows{0}));
        EXPECT_EQ(with(kTodoStatusInProgress), (Rows{1}));
        EXPECT_EQ(with(kTodoStatusReview), (Rows{2}));
        EXPECT_EQ(with(kTodoStatusDeferred), (Rows{3}));
        EXPECT_TRUE(with("Closed").empty()) << "a choice the list does not offer matches nothing";
    }

    TEST(TodoEntryFilterTest, AreaAndTagMustEqual) {
        TodoEntryQuery query;
        query.area = "engine";
        EXPECT_EQ(Filtered(query), (Rows{0, 2}));
        query.area = "Engine";
        EXPECT_TRUE(Filtered(query).empty());

        query = {};
        query.tag = "ui";
        EXPECT_EQ(Filtered(query), (Rows{0, 2}));
        query.tag = "u";
        EXPECT_TRUE(Filtered(query).empty()) << "a tag is whole";
    }

    TEST(TodoEntryFilterTest, MineIsTheSignedInNameWhateverItsCase) {
        TodoEntryQuery query;
        query.mine = true;
        TodoEntryFocus focus;
        focus.person = "some person";
        EXPECT_EQ(Filtered(query, focus), (Rows{0}));
        focus.person = "SOME PERSON";
        EXPECT_EQ(Filtered(query, focus), (Rows{0}));
        focus.person = "Some";
        EXPECT_TRUE(Filtered(query, focus).empty()) << "the whole name";

        EXPECT_TRUE(Filtered(query, {}).empty()) << "no name, no mine: an entry with no filedBy is not everyone's";
        query.mine = false;
        EXPECT_EQ(Filtered(query, {}).size(), 4U);
    }

    TEST(TodoEntryFilterTest, MineMatchesAnAgentNameAsText) {
        TodoEntry entry = MakeEntry("a", "A");
        entry.filedBy = "engine@host";
        EXPECT_TRUE(IsTodoEntryMine(entry, "Engine@Host"));
        EXPECT_FALSE(IsTodoEntryMine(entry, ""));
        entry.filedBy.clear();
        EXPECT_FALSE(IsTodoEntryMine(entry, ""));
    }

    TEST(TodoEntryFilterTest, AboutHereFollowsTheSelectedNodeOrAsset) {
        TodoEntryQuery query;
        query.aboutHere = true;
        TodoEntryFocus focus;
        focus.node = "/Main/Board";
        EXPECT_EQ(Filtered(query, focus), (Rows{0}));

        focus.node.clear();
        focus.asset = "assets/menu.ogg";
        EXPECT_EQ(Filtered(query, focus), (Rows{1, 2}));

        focus.node = "/Main/Menu";
        EXPECT_EQ(Filtered(query, focus), (Rows{1, 2})) << "either one is enough";
    }

    TEST(TodoEntryFilterTest, AboutHereWithNothingSelectedMatchesNothing) {
        TodoEntryQuery query;
        query.aboutHere = true;
        EXPECT_TRUE(Filtered(query, {}).empty()) << "entries with no node and no asset do not match an empty selection";
        query.aboutHere = false;
        EXPECT_EQ(Filtered(query, {}).size(), 4U);
    }

    TEST(TodoEntryFilterTest, SearchLooksAtIdTitleSummaryNoteBodyAndTagsAnyCase) {
        const auto find = [](StringView text) {
            TodoEntryQuery query;
            query.search = String(text);
            return Filtered(query);
        };
        EXPECT_EQ(find("BOARD-fix"), (Rows{0})) << "id";
        EXPECT_EQ(find("mix THE"), (Rows{1})) << "title";
        EXPECT_EQ(find("quieter"), (Rows{1})) << "summary";
        EXPECT_EQ(find("the artist"), (Rows{1})) << "status note";
        EXPECT_EQ(find("too loud"), (Rows{1})) << "body";
        EXPECT_EQ(find("AUDIO"), (Rows{1})) << "tag";
        EXPECT_EQ(find("menu"), (Rows{1, 2})) << "the body of one, the title of the other";
        EXPECT_TRUE(find("assets/menu.ogg").empty()) << "the context is not searched";
        EXPECT_TRUE(find("nothing like it").empty());
    }

    TEST(TodoEntryFilterTest, ABlankSearchFiltersNothingAndBlanksAroundAreIgnored) {
        TodoEntryQuery query;
        query.search = "   \t";
        EXPECT_EQ(Filtered(query).size(), 4U);
        query.search = "  later \n";
        EXPECT_EQ(Filtered(query), (Rows{3}));
    }

    TEST(TodoEntryFilterTest, ACyrillicTitleIsFoundByItsExactCaseOnly) {
        Vector<TodoEntry> list;
        list.push_back(MakeEntry("a", "Ошибка в Board"));
        TodoEntryQuery query;
        query.search = "Ошибка";
        EXPECT_EQ(FilterTodoEntries(list, query, {}), (Rows{0}));
        query.search = "ошибка";
        EXPECT_TRUE(FilterTodoEntries(list, query, {}).empty()) << "only ASCII letters fold, the limit the tab documents";
        query.search = "board";
        EXPECT_EQ(FilterTodoEntries(list, query, {}), (Rows{0}));
    }

    TEST(TodoEntryFilterTest, FiltersCombine) {
        TodoEntryQuery query;
        query.area = "engine";
        query.search = "menu";
        EXPECT_EQ(Filtered(query), (Rows{2}));

        query.tag = "web";
        EXPECT_TRUE(Filtered(query).empty());

        query = {};
        query.area = "engine";
        query.tag = "ui";
        query.status = String(kTodoStatusReview);
        query.aboutHere = true;
        TodoEntryFocus focus;
        focus.node = "/Main/Menu";
        EXPECT_EQ(Filtered(query, focus), (Rows{2}));
        focus.node = "/Main/Board";
        EXPECT_TRUE(Filtered(query, focus).empty());
    }

    TEST(TodoEntryFilterTest, TagsAreSortedOnceEachAndCapped) {
        EXPECT_EQ(CollectTodoTags(MakeList()), (Vector<String>{"audio", "ui", "web"}));
        EXPECT_TRUE(CollectTodoTags({}).empty());

        Vector<TodoEntry> many;
        TodoEntry entry = MakeEntry("a", "A");
        for (size_t i = 0; i < kMaxTodoTagRows + 5; ++i) {
            entry.tags.push_back(Format("tag{:04}", i));
        }
        many.push_back(entry);
        many.push_back(entry);
        EXPECT_EQ(CollectTodoTags(many).size(), kMaxTodoTagRows);
    }

    TEST(TodoEntryFilterTest, FactsListOnlyWhatTheEntryHas) {
        TodoEntry entry = MakeEntry("a", "A", "engine", "review");
        EXPECT_EQ(FormatTodoEntryFacts(entry), "engine \xC2\xB7 review");

        entry.statusDate = "2026-12-01";
        entry.priority = "high";
        entry.branch = "todo/x/a";
        entry.filedBy = "Some Person";
        entry.version = 7;
        EXPECT_EQ(FormatTodoEntryFacts(entry), "engine \xC2\xB7 review 2026-12-01 \xC2\xB7 priority high \xC2\xB7 todo/x/a \xC2\xB7 filed by Some Person \xC2\xB7 version 7");

        TodoEntry bare;
        EXPECT_TRUE(FormatTodoEntryFacts(bare).empty());
        bare.statusDate = "2026-12-01";
        EXPECT_EQ(FormatTodoEntryFacts(bare), "2026-12-01");
    }

    TEST(TodoEntryFilterTest, FactsAreCutAtACharacterBoundary) {
        TodoEntry entry = MakeEntry("a", "A");
        entry.branch = "x";
        for (int i = 0; i < 600; ++i) {
            entry.branch += "\xC3\xA9";
        }
        const String facts = FormatTodoEntryFacts(entry);

        EXPECT_LE(facts.size(), 1024U);
        EXPECT_GT(facts.size(), 1000U);
        EXPECT_EQ(static_cast<unsigned char>(facts.back()), 0xA9U) << "the last letter is whole, not its lead byte";
    }

    TEST(TodoEntryFilterTest, TheDashboardAddressIsTheRoadmapOfTheArea) {
        EXPECT_EQ(MakeTodoDashboardUrl("https://todo.example.org", "engine"), "https://todo.example.org/app/roadmap?area=engine");
        EXPECT_EQ(MakeTodoDashboardUrl("https://todo.example.org/", ""), "https://todo.example.org/app/roadmap");
        EXPECT_EQ(MakeTodoDashboardUrl("http://localhost:8000", "my area"), "http://localhost:8000/app/roadmap?area=my%20area");
        EXPECT_EQ(MakeTodoDashboardUrl("https://todo.example.org", "a&b=c#d"), "https://todo.example.org/app/roadmap?area=a%26b%3Dc%23d");
        EXPECT_EQ(MakeTodoDashboardUrl("https://todo.example.org", "\xD0\x98"), "https://todo.example.org/app/roadmap?area=%D0%98");
    }

    TEST(TodoEntryFilterTest, AnAddressTheSignInWouldRefuseGivesNoDashboard) {
        EXPECT_TRUE(MakeTodoDashboardUrl("", "engine").empty());
        EXPECT_TRUE(MakeTodoDashboardUrl("http://todo.example.org", "engine").empty()) << "plain http to a remote host";
        EXPECT_TRUE(MakeTodoDashboardUrl("https://user@todo.example.org", "engine").empty());
        EXPECT_TRUE(MakeTodoDashboardUrl("https://todo.example.org/path", "engine").empty());
        EXPECT_TRUE(MakeTodoDashboardUrl("javascript:alert(1)", "engine").empty());
    }

}  // namespace BECore::Tests
