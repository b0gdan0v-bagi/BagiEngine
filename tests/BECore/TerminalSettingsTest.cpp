// `terminal.json` of the editor's user folder: the last launcher and the chats that come back.

#include <BECore/File/File.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/Terminal/TerminalSettings.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    TEST(TerminalSettingsTest, RoundTripsTheLauncher) {
        const TestTempFolder folder("terminal_settings");
        const Path file(folder.PathOf(kTerminalSettingsFile.data()));
        TerminalSettings settings;
        settings.launcher = "opencode"_intern;
        const std::expected<void, String> written = WriteTerminalSettings(file, settings);
        ASSERT_TRUE(written) << written.error().c_str();
        EXPECT_EQ(LoadTerminalSettings(file).launcher, "opencode"_intern);
    }

    TEST(TerminalSettingsTest, AnythingUnreadableIsTheShellAndNothingIsWritten) {
        const TestTempFolder folder("terminal_settings");
        const Path file(folder.PathOf(kTerminalSettingsFile.data()));
        EXPECT_EQ(LoadTerminalSettings(file).launcher, EditorAgentKeys::shell);
        EXPECT_EQ(LoadTerminalSettings(Path()).launcher, EditorAgentKeys::shell);
        EXPECT_FALSE(GetFileInfo(file));

        for (const char* text : {"not json", "[]", R"({"launcher":""})", R"({"launcher":3})", R"({"launcher":null})", R"({})", ""}) {
            const TerminalSettings parsed = ParseTerminalSettings(text);
            EXPECT_EQ(parsed.launcher, EditorAgentKeys::shell) << text;
        }
        const Path bad(folder.Write("bad.json", "{not json"));
        EXPECT_EQ(LoadTerminalSettings(bad).launcher, EditorAgentKeys::shell);
        EXPECT_TRUE(LoadTerminalSettings(bad).broken);
    }

    TEST(TerminalSettingsTest, ReadsAKeyAndAByteOrderMark) {
        EXPECT_EQ(ParseTerminalSettings(R"({"launcher":"gemini"})").launcher, "gemini"_intern);
        EXPECT_EQ(ParseTerminalSettings("\xEF\xBB\xBF{\"launcher\":\"claude\"}").launcher, "claude"_intern);
    }

    TEST(TerminalSettingsTest, AnUnknownKeySurvivesAWrite) {
        const TestTempFolder folder("terminal_settings");
        const Path file(folder.Write("terminal.json", R"({"launcher":"claude","futureKey":{"a":[1,2]}})"));
        TerminalSettings settings = LoadTerminalSettings(file);
        EXPECT_EQ(settings.launcher, "claude"_intern);
        settings.launcher = "gemini"_intern;
        const std::expected<void, String> written = WriteTerminalSettings(file, settings);
        ASSERT_TRUE(written) << written.error().c_str();

        const std::expected<String, String> text = ReadTextFile(file);
        ASSERT_TRUE(text);
        EXPECT_NE(text->find("futureKey"), String::npos);
        EXPECT_EQ(LoadTerminalSettings(file).launcher, "gemini"_intern);
    }

    TEST(TerminalSettingsTest, AnUnreadableFileIsKeptAsBadBeforeTheFirstWrite) {
        const TestTempFolder folder("terminal_settings");
        const Path file(folder.Write("terminal.json", "{not json"));
        TerminalSettings settings = LoadTerminalSettings(file);
        ASSERT_TRUE(settings.broken);
        settings.launcher = "claude"_intern;
        ASSERT_TRUE(WriteTerminalSettings(file, settings));
        EXPECT_TRUE(GetFileInfo(Path(folder.PathOf("terminal.json.bad"))));
        EXPECT_FALSE(settings.broken);
        EXPECT_EQ(LoadTerminalSettings(file).launcher, "claude"_intern);

        settings.launcher = "gemini"_intern;
        ASSERT_TRUE(WriteTerminalSettings(file, settings));
        EXPECT_EQ(LoadTerminalSettings(file).launcher, "gemini"_intern);
        const std::expected<String, String> kept = ReadTextFile(folder.PathOf("terminal.json.bad"));
        ASSERT_TRUE(kept);
        EXPECT_EQ(*kept, "{not json");
    }

    TEST(TerminalSettingsTest, TheChatsAndTheNextIdRoundTrip) {
        const TestTempFolder folder("terminal_settings");
        const Path file(folder.PathOf(kTerminalSettingsFile.data()));
        TerminalSettings settings;
        settings.chats = {{2, "claude"_intern, "Claude 1"}, {7, EditorAgentKeys::shell, "Shell \xD0\xB6"}};
        settings.nextChatId = 12;
        const std::expected<void, String> written = WriteTerminalSettings(file, settings);
        ASSERT_TRUE(written) << written.error().c_str();

        const TerminalSettings loaded = LoadTerminalSettings(file);
        ASSERT_EQ(loaded.chats.size(), 2u);
        EXPECT_EQ(loaded.chats[0].id, 2u);
        EXPECT_EQ(loaded.chats[0].kind, "claude"_intern);
        EXPECT_EQ(loaded.chats[0].title, "Claude 1");
        EXPECT_EQ(loaded.chats[1].id, 7u);
        EXPECT_EQ(loaded.chats[1].title, "Shell \xD0\xB6");
        EXPECT_EQ(loaded.nextChatId, 12u);
    }

    TEST(TerminalSettingsTest, AChatEntryOfTheWrongTypeIsDroppedAndTheRestKept) {
        const TerminalSettings parsed = ParseTerminalSettings(R"({"nextChatId":4,"chats":[
            {"id":1,"kind":"claude","title":"Claude 1"},
            {"id":"2","kind":"shell","title":"x"},
            {"id":3,"kind":"","title":"x"},
            {"id":4,"kind":"shell"},
            {"id":0,"kind":"shell","title":"zero"},
            {"id":-5,"kind":"shell","title":"negative"},
            "text",
            {"id":5,"kind":"gemini","title":"Gemini 1"}]})");

        ASSERT_EQ(parsed.chats.size(), 2u);
        EXPECT_EQ(parsed.chats[0].id, 1u);
        EXPECT_EQ(parsed.chats[1].id, 5u);
        EXPECT_EQ(parsed.nextChatId, 4u);
    }

    TEST(TerminalSettingsTest, ATitleIsCleanedAndCutAt64Bytes) {
        const TerminalSettings parsed = ParseTerminalSettings(Format(R"({{"chats":[{{"id":1,"kind":"shell","title":"a\u001b[0mb{}"}}]}})", String(100, 'z')));

        ASSERT_EQ(parsed.chats.size(), 1u);
        EXPECT_EQ(parsed.chats[0].title.size(), kMaxTerminalChatTitleBytes);
        EXPECT_EQ(parsed.chats[0].title.substr(0, 6), "a[0mbz");
    }

    TEST(TerminalSettingsTest, AFileWithOnlyTheLauncherLoadsWithNoChats) {
        const TerminalSettings parsed = ParseTerminalSettings(R"({"launcher":"claude"})");

        EXPECT_EQ(parsed.launcher, "claude"_intern);
        EXPECT_TRUE(parsed.chats.empty());
        EXPECT_EQ(parsed.nextChatId, 1u);
        EXPECT_EQ(ParseTerminalSettings(R"({"chats":"x","nextChatId":"y"})").chats.size(), 0u);
    }

    TEST(TerminalSettingsTest, AWriteReplacesTheChatsAndKeepsUnknownKeys) {
        const TestTempFolder folder("terminal_settings");
        const Path file(folder.Write("terminal.json", R"({"chats":[{"id":1,"kind":"shell","title":"Shell 1"}],"nextChatId":2,"futureKey":true})"));
        TerminalSettings settings = LoadTerminalSettings(file);
        ASSERT_EQ(settings.chats.size(), 1u);
        settings.chats.clear();
        ASSERT_TRUE(WriteTerminalSettings(file, settings));

        EXPECT_TRUE(LoadTerminalSettings(file).chats.empty());
        const std::expected<String, String> text = ReadTextFile(file);
        ASSERT_TRUE(text);
        EXPECT_NE(text->find("futureKey"), String::npos);
        EXPECT_EQ(text->find("Shell 1"), String::npos);
    }

    namespace {

        TerminalChatsSnapshot OneChat(TerminalChatId id, const char* title) {
            return TerminalChatsSnapshot{{{id, EditorAgentKeys::shell, title}}, id + 1};
        }

        Vector<String> Titles(const Vector<TerminalRestoredChat>& chats) {
            Vector<String> titles;
            for (const TerminalRestoredChat& chat : chats) {
                titles.push_back(chat.title);
            }
            return titles;
        }

    }  // namespace

    TEST(TerminalChatStoreTest, ARunningEditorsChatsAreNeitherBroughtBackNorDroppedByAnother) {
        const TestTempFolder folder("terminal_store");
        const Path file(folder.PathOf(kTerminalSettingsFile.data()));
        {
            TerminalChatStore first;
            EXPECT_TRUE(first.Open(file).chats.empty());
            ASSERT_TRUE(first.Write(OneChat(1, "First"), "claude"_intern));

            TerminalChatStore second;
            const TerminalSettings opened = second.Open(file);
            EXPECT_TRUE(opened.chats.empty());
            EXPECT_EQ(opened.nextChatId, 2u);
            EXPECT_EQ(opened.launcher, "claude"_intern);
            // The id of the first one's chat, as two editors that started from one file give
            ASSERT_TRUE(second.Write(OneChat(1, "Second"), std::nullopt));

            EXPECT_EQ(Titles(LoadTerminalSettings(file).chats), (Vector<String>{"First", "Second"}));
            EXPECT_EQ(LoadTerminalSettings(file).launcher, "claude"_intern) << "no pick keeps the file's";
        }

        TerminalChatStore next;
        const TerminalSettings both = next.Open(file);
        ASSERT_EQ(Titles(both.chats), (Vector<String>{"First", "Second"}));
        EXPECT_NE(both.chats[0].id, both.chats[1].id);
        EXPECT_GT(both.nextChatId, std::max(both.chats[0].id, both.chats[1].id));
        TerminalChatStore meanwhile;
        EXPECT_TRUE(meanwhile.Open(file).chats.empty()) << "brought back once";

        // One of the two was closed: it goes, whichever editor had written it
        ASSERT_TRUE(next.Write(TerminalChatsSnapshot{{both.chats[1]}, both.nextChatId}, std::nullopt));
        EXPECT_EQ(Titles(LoadTerminalSettings(file).chats), (Vector<String>{"Second"}));
    }

    TEST(TerminalChatStoreTest, AFileWithNoSlotsIsBroughtBackByOneEditorOnly) {
        const TestTempFolder folder("terminal_store");
        const Path file(folder.Write("terminal.json", R"({"chats":[{"id":1,"kind":"shell","title":"Shell 1"},{"id":2,"kind":"shell","title":"Shell 2"}],"nextChatId":3})"));
        TerminalChatStore first;
        TerminalChatStore second;

        EXPECT_EQ(first.Open(file).chats.size(), 2u);
        EXPECT_TRUE(second.Open(file).chats.empty());
    }

    TEST(TerminalChatStoreTest, ChatsThatDoNotFitWaitForAnotherEditor) {
        const TestTempFolder folder("terminal_store");
        const Path file(folder.PathOf(kTerminalSettingsFile.data()));
        constexpr TerminalChatId kEach = kMaxTerminalChats / 2 + 1;
        TerminalSettings saved;
        for (TerminalChatId id = 1; id <= 2 * kEach; ++id) {
            saved.chats.push_back({id, EditorAgentKeys::shell, "Shell", id <= kEach ? 1u : 2u});
        }
        ASSERT_TRUE(WriteTerminalSettings(file, saved));

        TerminalChatStore first;
        const TerminalSettings opened = first.Open(file);
        EXPECT_EQ(opened.chats.size(), kEach);
        ASSERT_TRUE(first.Write(TerminalChatsSnapshot{opened.chats, opened.nextChatId}, std::nullopt));
        EXPECT_EQ(LoadTerminalSettings(file).chats.size(), 2 * kEach) << "what was not brought back stays in the file";

        TerminalChatStore second;
        EXPECT_EQ(second.Open(file).chats.size(), kEach);
    }

    TEST(TerminalChatStoreTest, AnEditorWithNoSlotLeftRemembersNoChats) {
        const TestTempFolder folder("terminal_store");
        const Path file(folder.PathOf(kTerminalSettingsFile.data()));
        Vector<UniquePtr<TerminalChatStore>> running;
        for (uint32_t i = 0; i < kMaxTerminalChatSlots; ++i) {
            running.push_back(MakeUnique<TerminalChatStore>());
            static_cast<void>(running.back()->Open(file));
        }
        ASSERT_TRUE(running.front()->Write(OneChat(1, "First"), std::nullopt));

        TerminalChatStore extra;
        EXPECT_TRUE(extra.Open(file).chats.empty());
        ASSERT_TRUE(extra.Write(OneChat(1, "Extra"), "gemini"_intern));

        EXPECT_EQ(Titles(LoadTerminalSettings(file).chats), (Vector<String>{"First"}));
        EXPECT_EQ(LoadTerminalSettings(file).launcher, "gemini"_intern);
    }

    TEST(TerminalChatStoreTest, AKeyTheAgentListLacksIsWrittenBackAsItWas) {
        const TestTempFolder folder("terminal_store");
        const Path file(folder.Write("terminal.json", R"({"launcher":"my-agent","chats":[{"id":4,"kind":"gone-agent","title":"Gone 2"}],"nextChatId":5})"));
        TerminalChatStore store;
        TerminalChats chats;
        const TerminalSettings opened = store.Open(file);
        chats.Restore(opened.chats, opened.nextChatId);
        ASSERT_EQ(chats.GetCount(), 1u);

        ASSERT_TRUE(store.Write(chats.Snapshot(), std::nullopt));
        TerminalSettings written = LoadTerminalSettings(file);
        EXPECT_EQ(written.launcher, "my-agent"_intern);
        ASSERT_EQ(written.chats.size(), 1u);
        EXPECT_EQ(written.chats[0].kind, "gone-agent"_intern);
        EXPECT_EQ(written.chats[0].title, "Gone 2");

        ASSERT_TRUE(store.Write(chats.Snapshot(), "claude"_intern));
        written = LoadTerminalSettings(file);
        EXPECT_EQ(written.launcher, "claude"_intern);
        ASSERT_EQ(written.chats.size(), 1u);
        EXPECT_EQ(written.chats[0].kind, "gone-agent"_intern);
    }

}  // namespace BECore::Tests
