#include <BECore/File/File.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/Todo/TodoOutbox.h>
#include <Widgets/Todo/TodoStoreJson.h>
#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace BECore::Tests {

    namespace {

        constexpr StringView kStore = "https://todo.example.org";
        constexpr StringView kSecretTitle = "Private title of the person";
        constexpr StringView kSecretBody = "private-body-text-4711";

        bool Has(const String& text, StringView part) {
            return text.find(part.data(), 0, part.size()) != String::npos;
        }

        TodoNewEntry MakeEntry(StringView id) {
            TodoNewEntry entry;
            entry.id = String(id);
            entry.area = "engine";
            entry.title = String(kSecretTitle);
            entry.body = String(kSecretBody);
            entry.inbox = true;
            return entry;
        }

        /// An outbox of @p count waiting entries `e1`, `e2`, ...
        TodoOutbox MakeOutbox(int count) {
            TodoOutbox outbox;
            for (int i = 1; i <= count; ++i) {
                EXPECT_TRUE(outbox.Add(MakeEntry(Format("e{}", i)), String(kStore)).has_value());
            }
            return outbox;
        }

        class TodoOutboxTest : public ::testing::Test {
        protected:
            Path User() const {
                return Path(_folder.PathOf("user"));
            }

            Path OutboxFile() const {
                return User() / kTodoOutboxFile;
            }

            Path BadFile(StringView suffix = ".bad") const {
                return Path(Format("{}{}", OutboxFile().View(), suffix));
            }

            /// A file as the editor keeps it (private)
            void PutFile(StringView text) const {
                ASSERT_TRUE(WritePrivateFile(OutboxFile().View(), text).has_value());
            }

            TodoOutboxLoad Load() const {
                auto read = ReadTodoOutbox(User());
                EXPECT_TRUE(read.has_value()) << (read ? "" : read.error().c_str());
                return read ? std::move(*read) : TodoOutboxLoad{};
            }

            TestTempFolder _folder{"BagiTodoOutboxTest"};
        };

    }  // namespace

    TEST(TodoOutboxStateTest, AnOutboxKeepsTheOrderAndSendsTheOldestWaitingFirst) {
        TodoOutbox outbox = MakeOutbox(3);
        ASSERT_EQ(outbox.Items().size(), 3U);
        ASSERT_NE(outbox.NextToSend(kStore), nullptr);
        EXPECT_EQ(outbox.NextToSend(kStore)->entry.id, "e1");

        ASSERT_TRUE(outbox.MarkSending("e1"));
        EXPECT_EQ(outbox.Items()[0].state, TodoOutboxState::Sending);
        ASSERT_NE(outbox.NextToSend(kStore), nullptr);
        EXPECT_EQ(outbox.NextToSend(kStore)->entry.id, "e2");

        EXPECT_TRUE(outbox.OnDone("e1"));
        EXPECT_EQ(outbox.Items().size(), 2U);
        EXPECT_EQ(outbox.Items()[0].entry.id, "e2");
        EXPECT_EQ(MakeOutbox(0).NextToSend(kStore), nullptr);
    }

    TEST(TodoOutboxStateTest, OfflineBringsASendingItemBackAndARefusalIsNeverRetriedByItself) {
        TodoOutbox outbox = MakeOutbox(2);
        ASSERT_TRUE(outbox.MarkSending("e1"));
        EXPECT_TRUE(outbox.OnOffline("e1"));
        EXPECT_EQ(outbox.Items()[0].state, TodoOutboxState::Waiting);

        ASSERT_TRUE(outbox.MarkSending("e1"));
        EXPECT_TRUE(outbox.OnRefused("e1", "an id is taken"));
        EXPECT_EQ(outbox.Items()[0].state, TodoOutboxState::Refused);
        EXPECT_EQ(outbox.Items()[0].refusal, "an id is taken");
        ASSERT_NE(outbox.NextToSend(kStore), nullptr);
        EXPECT_EQ(outbox.NextToSend(kStore)->entry.id, "e2");

        EXPECT_TRUE(outbox.Retry("e1"));
        EXPECT_EQ(outbox.Items()[0].state, TodoOutboxState::Waiting);
        EXPECT_TRUE(outbox.Items()[0].refusal.empty());
        EXPECT_EQ(outbox.NextToSend(kStore)->entry.id, "e1");
    }

    TEST(TodoOutboxStateTest, OnlyAnEntryOfTheAskedStoreIsNextAndARenameStartsAfresh) {
        TodoOutbox outbox = MakeOutbox(2);
        ASSERT_TRUE(outbox.Add(MakeEntry("no-store")).has_value());
        ASSERT_TRUE(outbox.SetStore("e1", "https://other.example.org"));

        ASSERT_NE(outbox.NextToSend(kStore), nullptr);
        EXPECT_EQ(outbox.NextToSend(kStore)->entry.id, "e2");
        EXPECT_EQ(outbox.NextToSend(""), nullptr) << "an entry of no store is not sent signed out";

        ASSERT_TRUE(outbox.MarkSent("e2", true));
        EXPECT_FALSE(outbox.Rename("e2", "e1")) << "a taken id";
        ASSERT_TRUE(outbox.Rename("e2", "e2-2"));
        ASSERT_NE(outbox.Find("e2-2"), nullptr);
        EXPECT_FALSE(outbox.Find("e2-2")->sent);
        EXPECT_EQ(outbox.Find("e2-2")->store, kStore);
    }

    TEST_F(TodoOutboxTest, TheStoreAndTheTryOfARowSurviveTheFileAndAreNotInTheRequest) {
        TodoOutbox outbox;
        ASSERT_TRUE(outbox.Add(MakeEntry("tried"), String(kStore)).has_value());
        ASSERT_TRUE(outbox.Add(MakeEntry("fresh")).has_value());
        ASSERT_TRUE(outbox.MarkSent("tried", true));
        ASSERT_TRUE(WriteTodoOutbox(User(), outbox).has_value());

        const TodoOutboxLoad load = Load();

        ASSERT_EQ(load.outbox.Items().size(), 2U);
        EXPECT_EQ(load.outbox.Items()[0].store, kStore);
        EXPECT_TRUE(load.outbox.Items()[0].sent);
        EXPECT_TRUE(load.outbox.Items()[1].store.empty());
        EXPECT_FALSE(load.outbox.Items()[1].sent);
        const String body = WriteTodoNewEntry(load.outbox.Items()[0].entry);
        EXPECT_FALSE(Has(body, "store")) << body;
        EXPECT_FALSE(Has(body, "sent")) << body;
    }

    TEST(TodoOutboxStateTest, ARefusalWithNoWordsGetsOneAndALongOneIsCut) {
        TodoOutbox outbox = MakeOutbox(2);
        ASSERT_TRUE(outbox.MarkSending("e1"));
        ASSERT_TRUE(outbox.OnRefused("e1", ""));
        EXPECT_FALSE(outbox.Items()[0].refusal.empty());

        ASSERT_TRUE(outbox.MarkSending("e2"));
        ASSERT_TRUE(outbox.OnRefused("e2", String(kMaxTodoRefusalBytes + 50, 'x')));
        EXPECT_EQ(outbox.Items()[1].refusal.size(), kMaxTodoRefusalBytes);
    }

    TEST(TodoOutboxStateTest, ATransitionThatDoesNotApplyChangesNothing) {
        TodoOutbox outbox = MakeOutbox(1);
        const uint32_t version = outbox.GetVersion();

        EXPECT_FALSE(outbox.MarkSending("missing"));
        EXPECT_FALSE(outbox.OnDone("missing"));
        EXPECT_FALSE(outbox.OnOffline("e1")) << "not Sending";
        EXPECT_FALSE(outbox.OnRefused("e1", "x")) << "not Sending";
        EXPECT_FALSE(outbox.Retry("e1")) << "not Refused";
        EXPECT_FALSE(outbox.Discard("missing"));
        EXPECT_FALSE(outbox.TakeForEdit("e1").has_value()) << "not Refused";
        EXPECT_EQ(outbox.GetVersion(), version);

        ASSERT_TRUE(outbox.MarkSending("e1"));
        EXPECT_FALSE(outbox.MarkSending("e1")) << "already Sending";
        EXPECT_FALSE(outbox.Discard("e1")) << "its request is on its way";
        EXPECT_FALSE(outbox.Retry("e1"));
        EXPECT_EQ(outbox.Items().size(), 1U);
    }

    TEST(TodoOutboxStateTest, TheVersionMovesOnEveryChange) {
        TodoOutbox outbox;
        uint32_t version = outbox.GetVersion();
        const auto moved = [&] {
            const bool changed = outbox.GetVersion() != version;
            version = outbox.GetVersion();
            return changed;
        };
        ASSERT_TRUE(outbox.Add(MakeEntry("a")).has_value());
        EXPECT_TRUE(moved());
        ASSERT_TRUE(outbox.MarkSending("a"));
        EXPECT_TRUE(moved());
        ASSERT_TRUE(outbox.OnRefused("a", "no"));
        EXPECT_TRUE(moved());
        ASSERT_TRUE(outbox.Retry("a"));
        EXPECT_TRUE(moved());
        ASSERT_TRUE(outbox.Discard("a"));
        EXPECT_TRUE(moved());
    }

    TEST(TodoOutboxStateTest, ARefusedItemLeavesForEditingWithItsEntry) {
        TodoOutbox outbox = MakeOutbox(2);
        ASSERT_TRUE(outbox.MarkSending("e2"));
        ASSERT_TRUE(outbox.OnRefused("e2", "no"));

        const Optional<TodoNewEntry> entry = outbox.TakeForEdit("e2");

        ASSERT_TRUE(entry.has_value());
        EXPECT_EQ(entry->id, "e2");
        EXPECT_EQ(entry->body, kSecretBody);
        EXPECT_EQ(outbox.Items().size(), 1U);
        EXPECT_EQ(outbox.Find("e2"), nullptr);
    }

    TEST(TodoOutboxStateTest, TheOutboxIsLimitedAndAnIdIsQueuedOnce) {
        TodoOutbox outbox = MakeOutbox(static_cast<int>(kMaxTodoOutbox));
        const auto full = outbox.Add(MakeEntry("one-more"));
        ASSERT_FALSE(full.has_value());
        EXPECT_FALSE(full.error().empty());
        EXPECT_EQ(outbox.Items().size(), kMaxTodoOutbox);

        TodoOutbox small = MakeOutbox(1);
        const auto twice = small.Add(MakeEntry("e1"));
        ASSERT_FALSE(twice.has_value());
        EXPECT_EQ(small.Items().size(), 1U);
        EXPECT_FALSE(small.Add(TodoNewEntry{}).has_value());
    }

    TEST(TodoOutboxStateTest, EntriesTooBigForTheFileAreRefusedBeforeTheFileWouldNotLoad) {
        TodoOutbox outbox;
        TodoNewEntry big = MakeEntry("big");
        big.body = String(kMaxTodoTextBytes, 'x');
        int added = 0;
        for (int i = 0; i < static_cast<int>(kMaxTodoOutbox); ++i) {
            big.id = Format("big{}", i);
            if (!outbox.Add(big)) {
                break;
            }
            ++added;
        }
        EXPECT_LT(static_cast<size_t>(added), kMaxTodoOutbox);
        EXPECT_GT(added, 0);
    }

    TEST_F(TodoOutboxTest, WhateverAddAcceptsIsWrittenAndReadBack) {
        TodoOutbox outbox;
        TodoNewEntry big = MakeEntry("big");
        big.body = String(kMaxTodoTextBytes, 'x');
        big.context = Format(R"({{"log": "{}"}})", String(kMaxTodoTextBytes - 100, 'y'));
        for (int i = 0; i < static_cast<int>(kMaxTodoOutbox); ++i) {
            big.id = Format("big{}", i);
            if (!outbox.Add(big)) {
                break;
            }
        }
        ASSERT_TRUE(WriteTodoOutbox(User(), outbox).has_value());
        EXPECT_LE(GetFileInfo(OutboxFile().View())->size, kMaxTodoOutboxFileBytes);

        const TodoOutboxLoad load = Load();

        EXPECT_EQ(load.outbox.Items().size(), outbox.Items().size());
        EXPECT_TRUE(load.notice.empty());
    }

    TEST_F(TodoOutboxTest, EveryFieldSurvivesTheFile) {
        TodoOutbox outbox;
        TodoNewEntry full = MakeEntry("full-one");
        full.title = "\xD0\x97\xD0\xB0\xD0\xB3\xD0\xBE\xD0\xBB\xD0\xBE\xD0\xB2\xD0\xBE\xD0\xBA \"quoted\"";
        full.body = "line one\nline \xE2\x82\xAC two\t\"q\"";
        full.status = "inbox";
        full.priority = "high";
        full.tags = {"ui", "web"};
        full.newTags = {"fresh"};
        full.context = String(R"({"branch":"main","log":["a\nb",")") + "\xC3\xA9" + R"("],"node":"/root"})";
        ASSERT_TRUE(outbox.Add(full).has_value());
        ASSERT_TRUE(outbox.Add(MakeEntry("second")).has_value());
        ASSERT_TRUE(outbox.MarkSending("second"));
        ASSERT_TRUE(outbox.OnRefused("second", "the store said \"no\""));
        ASSERT_TRUE(outbox.Add(MakeEntry("third")).has_value());
        ASSERT_TRUE(outbox.MarkSending("third"));

        ASSERT_TRUE(WriteTodoOutbox(User(), outbox).has_value());
        const TodoOutboxLoad load = Load();

        ASSERT_EQ(load.outbox.Items().size(), 3U);
        EXPECT_TRUE(load.notice.empty());
        const TodoNewEntry& back = load.outbox.Items()[0].entry;
        EXPECT_EQ(back.id, full.id);
        EXPECT_EQ(back.area, full.area);
        EXPECT_EQ(back.title, full.title);
        EXPECT_EQ(back.body, full.body);
        EXPECT_EQ(back.status, full.status);
        EXPECT_EQ(back.priority, full.priority);
        EXPECT_EQ(back.inbox, full.inbox);
        EXPECT_EQ(back.tags, full.tags);
        EXPECT_EQ(back.newTags, full.newTags);
        EXPECT_EQ(back.context, full.context);
        EXPECT_EQ(load.outbox.Items()[0].state, TodoOutboxState::Waiting);
        EXPECT_EQ(load.outbox.Items()[1].state, TodoOutboxState::Refused);
        EXPECT_EQ(load.outbox.Items()[1].refusal, "the store said \"no\"");
        EXPECT_EQ(load.outbox.Items()[2].state, TodoOutboxState::Waiting) << "a Sending item is not on disk as such";
    }

    TEST_F(TodoOutboxTest, TheFileIsSortedIndentedAndPrivate) {
        ASSERT_TRUE(WriteTodoOutbox(User(), MakeOutbox(1)).has_value());

        EXPECT_TRUE(IsPrivateFile(OutboxFile().View()));
        const String text = ReadFile(OutboxFile());
        EXPECT_LT(text.find("\"entries\""), text.find("\"version\""));
        EXPECT_TRUE(Has(text, "\n  \"entries\": [\n    {\n      \"area\": \"engine\""));
        EXPECT_TRUE(Has(text, "\"version\": 1"));
    }

    TEST_F(TodoOutboxTest, AChangeIsMadeOnWhatTheFileHoldsNow) {
        ASSERT_TRUE(ChangeTodoOutbox(User(), [](TodoOutbox& outbox) { return outbox.Add(MakeEntry("first")); }).has_value());
        const auto changed = ChangeTodoOutbox(User(), [](TodoOutbox& outbox) { return outbox.Add(MakeEntry("second")); });
        ASSERT_TRUE(changed.has_value()) << changed.error().c_str();
        EXPECT_EQ(changed->outbox.Items().size(), 2U);
        EXPECT_EQ(Load().outbox.Items().size(), 2U);
    }

    TEST_F(TodoOutboxTest, AChangeThatDoesNothingOrFailsWritesNothing) {
        const auto nothing = [](TodoOutbox&) -> std::expected<void, String> { return {}; };
        ASSERT_TRUE(ChangeTodoOutbox(User(), nothing).has_value());
        EXPECT_FALSE(PathExists(OutboxFile()));

        // A layout of its own: a write would lay it out the editor's way
        constexpr StringView kText = R"({"version": 1, "entries": [{"id": "a", "area": "engine", "title": "T", "body": "", "inbox": true}]})";
        PutFile(kText);
        ASSERT_TRUE(ChangeTodoOutbox(User(), nothing).has_value());
        const auto failed = ChangeTodoOutbox(User(), [](TodoOutbox& outbox) -> std::expected<void, String> {
            outbox.Discard("a");
            return std::unexpected(String("no"));
        });
        ASSERT_FALSE(failed.has_value());
        EXPECT_EQ(failed.error(), "no");
        EXPECT_EQ(ReadFile(OutboxFile()), kText);
    }

    TEST_F(TodoOutboxTest, NoFolderAndNoFileAreAnEmptyOutbox) {
        const auto noFolder = ReadTodoOutbox(Path());
        ASSERT_TRUE(noFolder.has_value());
        EXPECT_TRUE(noFolder->outbox.Items().empty());
        EXPECT_TRUE(noFolder->notice.empty());

        EXPECT_TRUE(Load().outbox.Items().empty());
        EXPECT_FALSE(WriteTodoOutbox(Path(), MakeOutbox(1)).has_value());
    }

    TEST_F(TodoOutboxTest, UnknownKeysAndTheByteOrderMarkAreHandled) {
        PutFile("\xEF\xBB\xBF{\"entries\": [{\"id\": \"a\", \"title\": \"T\", \"area\": \"engine\", \"body\": \"\", \"future\": 1}], \"version\": 1, \"futureKey\": {\"b\": [1, 2], \"a\": true}}");

        TodoOutboxLoad load = Load();
        ASSERT_EQ(load.outbox.Items().size(), 1U);
        EXPECT_TRUE(load.notice.empty());
        EXPECT_FALSE(PathExists(BadFile()));

        ASSERT_TRUE(WriteTodoOutbox(User(), load.outbox).has_value());
        const String text = ReadFile(OutboxFile());
        EXPECT_TRUE(Has(text, "\"futureKey\"")) << text;
        EXPECT_TRUE(Has(text, "\"b\": [")) << text;
        EXPECT_EQ(Load().outbox.Items().size(), 1U);
    }

    TEST_F(TodoOutboxTest, AFileThatDoesNotParseIsKeptAsBadAndTheOutboxStartsEmpty) {
        const String broken = Format("{{\"entries\": [{{\"id\": \"a\", \"title\": \"{}\"", kSecretTitle);
        PutFile(broken);

        const TodoOutboxLoad load = Load();

        EXPECT_TRUE(load.outbox.Items().empty());
        EXPECT_TRUE(Has(load.notice, ".bad")) << load.notice;
        EXPECT_FALSE(Has(load.notice, kSecretTitle));
        EXPECT_FALSE(PathExists(OutboxFile()));
        EXPECT_EQ(ReadFile(BadFile()), broken);
    }

    TEST_F(TodoOutboxTest, ABadFileIsNeverOverwrittenByTheNextOne) {
        PutFile("first {");
        ASSERT_TRUE(Load().outbox.Items().empty());
        PutFile("second {");
        const TodoOutboxLoad load = Load();

        EXPECT_TRUE(Has(load.notice, ".bad.2")) << load.notice;
        EXPECT_EQ(ReadFile(BadFile()), "first {");
        EXPECT_EQ(ReadFile(BadFile(".bad.2")), "second {");
    }

    TEST_F(TodoOutboxTest, AFileThatIsNoObjectOrNoListOrFromANewerEditorIsKept) {
        for (const StringView text : {StringView("[1, 2]"), StringView(R"({"entries": 5})"), StringView(R"({"entries": [], "version": 2})")}) {
            PutFile(text);
            const TodoOutboxLoad load = Load();
            EXPECT_TRUE(load.outbox.Items().empty()) << String(text);
            EXPECT_FALSE(load.notice.empty()) << String(text);
            EXPECT_FALSE(PathExists(OutboxFile())) << String(text);
        }
        EXPECT_TRUE(PathExists(BadFile(".bad.3")));
    }

    TEST_F(TodoOutboxTest, AFileOverTheLimitIsKeptAsBadWithoutBeingRead) {
        PutFile(String(kMaxTodoOutboxFileBytes + 1, ' '));

        const TodoOutboxLoad load = Load();

        EXPECT_TRUE(load.outbox.Items().empty());
        EXPECT_TRUE(Has(load.notice, ".bad")) << load.notice;
        EXPECT_TRUE(PathExists(BadFile()));
    }

    TEST_F(TodoOutboxTest, RowsThatAreNoEntryAreCountedAndTheFileIsCopiedNotMoved) {
        const String text = Format(
            R"({{"entries": [{{"id": "a", "title": "{0}", "area": "engine"}}, {{"id": "", "title": "no id"}}, "text", {{"id": "a", "title": "same id"}}, {{"id": "b", "title": "B", "area": "engine"}}], "version": 1}})",
            kSecretTitle);
        PutFile(text);

        const TodoOutboxLoad load = Load();

        ASSERT_EQ(load.outbox.Items().size(), 2U);
        EXPECT_EQ(load.outbox.Items()[1].entry.id, "b");
        EXPECT_TRUE(Has(load.notice, "3")) << load.notice;
        EXPECT_TRUE(Has(load.notice, ".bad")) << load.notice;
        EXPECT_FALSE(Has(load.notice, kSecretTitle));
        EXPECT_EQ(ReadFile(OutboxFile()), text) << "the file stays until the editor writes the outbox";
        EXPECT_EQ(ReadFile(BadFile()), text);
        EXPECT_TRUE(IsPrivateFile(BadFile().View()));
    }

    TEST_F(TodoOutboxTest, AFileReadAgainAndAgainIsCopiedOnce) {
        PutFile(R"({"version": 1, "entries": [{"nothing": "here"}]})");
        EXPECT_FALSE(Load().notice.empty());
        EXPECT_FALSE(Load().notice.empty());
        EXPECT_TRUE(PathExists(BadFile()));
        EXPECT_FALSE(PathExists(BadFile(".bad.2")));
    }

    TEST_F(TodoOutboxTest, MoreRowsThanTheLimitAreKeptInTheCopy) {
        String text = "{\"entries\": [";
        for (size_t i = 0; i < kMaxTodoOutbox + 2; ++i) {
            text += Format("{}{{\"id\": \"e{}\", \"title\": \"T\", \"area\": \"engine\"}}", i == 0 ? "" : ",", i);
        }
        text += "]}";
        PutFile(text);

        const TodoOutboxLoad load = Load();

        EXPECT_EQ(load.outbox.Items().size(), kMaxTodoOutbox);
        EXPECT_FALSE(load.notice.empty());
        EXPECT_EQ(ReadFile(BadFile()), text);
    }

    TEST_F(TodoOutboxTest, AFileOthersCanReadIsRefusedByNameAndLeftAlone) {
#ifdef _WIN32
        GTEST_SKIP() << "Windows has no file mode to ask: the file takes the rights of the user's folder";
#else
        ASSERT_TRUE(WriteTodoOutbox(User(), MakeOutbox(1)).has_value());
        ASSERT_EQ(::chmod(String(OutboxFile().View()).c_str(), 0644), 0);
        const String before = ReadFile(OutboxFile());

        const auto read = ReadTodoOutbox(User());

        ASSERT_FALSE(read.has_value());
        EXPECT_TRUE(Has(read.error(), kTodoOutboxFile));
        EXPECT_FALSE(Has(read.error(), kSecretTitle));
        EXPECT_EQ(ReadFile(OutboxFile()), before);
        EXPECT_FALSE(PathExists(BadFile()));
#endif
    }

    TEST_F(TodoOutboxTest, AWriteThatFailsKeepsTheOldFile) {
        TodoOutbox outbox = MakeOutbox(1);
        ASSERT_TRUE(WriteTodoOutbox(User(), outbox).has_value());
        const String before = ReadFile(OutboxFile());
        ASSERT_TRUE(outbox.Add(MakeEntry("another")).has_value());
        MakeDirectory(Path(Format("{}.tmp", OutboxFile().View())));

        const auto written = WriteTodoOutbox(User(), outbox);

        EXPECT_FALSE(written.has_value());
        EXPECT_EQ(ReadFile(OutboxFile()), before);
    }

    TEST_F(TodoOutboxTest, AnOutboxTooBigForTheFileIsNotWritten) {
        TodoOutbox outbox;
        size_t bytes = 0;
        for (size_t i = 0; bytes <= kMaxTodoOutboxFileBytes; ++i) {
            TodoNewEntry entry = MakeEntry(Format("e{}", i));
            entry.body = String(kMaxTodoTextBytes, 'x');
            entry.context = Format(R"({{"log": "{}"}})", String(kMaxTodoTextBytes - 100, 'y'));
            bytes += entry.body.size() + entry.context.size();
            ASSERT_TRUE(outbox.Restore(std::move(entry), {})) << i;
        }

        const auto written = WriteTodoOutbox(User(), outbox);

        ASSERT_FALSE(written.has_value());
        EXPECT_FALSE(PathExists(OutboxFile()));
        EXPECT_FALSE(Has(written.error(), kSecretTitle));
    }

}  // namespace BECore::Tests
