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
        settings.launcher = TerminalLauncherKind::OpenCode;
        const std::expected<void, String> written = WriteTerminalSettings(file, settings);
        ASSERT_TRUE(written) << written.error().c_str();
        EXPECT_EQ(LoadTerminalSettings(file).launcher, TerminalLauncherKind::OpenCode);
    }

    TEST(TerminalSettingsTest, AnythingUnreadableIsTheShellAndNothingIsWritten) {
        const TestTempFolder folder("terminal_settings");
        const Path file(folder.PathOf(kTerminalSettingsFile.data()));
        EXPECT_EQ(LoadTerminalSettings(file).launcher, TerminalLauncherKind::Shell);
        EXPECT_EQ(LoadTerminalSettings(Path()).launcher, TerminalLauncherKind::Shell);
        EXPECT_FALSE(GetFileInfo(file));

        for (const char* text : {"not json", "[]", R"({"launcher":"vim"})", R"({"launcher":3})", R"({"launcher":null})", R"({})", ""}) {
            const TerminalSettings parsed = ParseTerminalSettings(text);
            EXPECT_EQ(parsed.launcher, TerminalLauncherKind::Shell) << text;
        }
        const Path bad(folder.Write("bad.json", "{not json"));
        EXPECT_EQ(LoadTerminalSettings(bad).launcher, TerminalLauncherKind::Shell);
        EXPECT_TRUE(LoadTerminalSettings(bad).unreadable);
    }

    TEST(TerminalSettingsTest, ReadsAKeyAndAByteOrderMark) {
        EXPECT_EQ(ParseTerminalSettings(R"({"launcher":"gemini"})").launcher, TerminalLauncherKind::Gemini);
        EXPECT_EQ(ParseTerminalSettings("\xEF\xBB\xBF{\"launcher\":\"claude\"}").launcher, TerminalLauncherKind::Claude);
    }

    TEST(TerminalSettingsTest, AnUnknownKeySurvivesAWrite) {
        const TestTempFolder folder("terminal_settings");
        const Path file(folder.Write("terminal.json", R"({"launcher":"claude","futureKey":{"a":[1,2]}})"));
        TerminalSettings settings = LoadTerminalSettings(file);
        EXPECT_EQ(settings.launcher, TerminalLauncherKind::Claude);
        settings.launcher = TerminalLauncherKind::Gemini;
        const std::expected<void, String> written = WriteTerminalSettings(file, settings);
        ASSERT_TRUE(written) << written.error().c_str();

        const std::expected<String, String> text = ReadTextFile(file);
        ASSERT_TRUE(text);
        EXPECT_NE(text->find("futureKey"), String::npos);
        EXPECT_EQ(LoadTerminalSettings(file).launcher, TerminalLauncherKind::Gemini);
    }

    TEST(TerminalSettingsTest, AnUnreadableFileIsKeptAsBadBeforeTheFirstWrite) {
        const TestTempFolder folder("terminal_settings");
        const Path file(folder.Write("terminal.json", "{not json"));
        TerminalSettings settings = LoadTerminalSettings(file);
        ASSERT_TRUE(settings.unreadable);
        settings.launcher = TerminalLauncherKind::Claude;
        ASSERT_TRUE(WriteTerminalSettings(file, settings));
        EXPECT_TRUE(GetFileInfo(Path(folder.PathOf("terminal.json.bad"))));
        EXPECT_FALSE(settings.unreadable);
        EXPECT_EQ(LoadTerminalSettings(file).launcher, TerminalLauncherKind::Claude);

        settings.launcher = TerminalLauncherKind::Gemini;
        ASSERT_TRUE(WriteTerminalSettings(file, settings));
        EXPECT_EQ(LoadTerminalSettings(file).launcher, TerminalLauncherKind::Gemini);
        const std::expected<String, String> kept = ReadTextFile(folder.PathOf("terminal.json.bad"));
        ASSERT_TRUE(kept);
        EXPECT_EQ(*kept, "{not json");
    }

    TEST(TerminalSettingsTest, TheChatsAndTheNextIdRoundTrip) {
        const TestTempFolder folder("terminal_settings");
        const Path file(folder.PathOf(kTerminalSettingsFile.data()));
        TerminalSettings settings;
        settings.chats = {{2, TerminalLauncherKind::Claude, "Claude 1"}, {7, TerminalLauncherKind::Shell, "Shell \xD0\xB6"}};
        settings.nextChatId = 12;
        const std::expected<void, String> written = WriteTerminalSettings(file, settings);
        ASSERT_TRUE(written) << written.error().c_str();

        const TerminalSettings loaded = LoadTerminalSettings(file);
        ASSERT_EQ(loaded.chats.size(), 2u);
        EXPECT_EQ(loaded.chats[0].id, 2u);
        EXPECT_EQ(loaded.chats[0].kind, TerminalLauncherKind::Claude);
        EXPECT_EQ(loaded.chats[0].title, "Claude 1");
        EXPECT_EQ(loaded.chats[1].id, 7u);
        EXPECT_EQ(loaded.chats[1].title, "Shell \xD0\xB6");
        EXPECT_EQ(loaded.nextChatId, 12u);
    }

    TEST(TerminalSettingsTest, AChatEntryOfTheWrongTypeIsDroppedAndTheRestKept) {
        const TerminalSettings parsed = ParseTerminalSettings(R"({"nextChatId":4,"chats":[
            {"id":1,"kind":"claude","title":"Claude 1"},
            {"id":"2","kind":"shell","title":"x"},
            {"id":3,"kind":"vim","title":"x"},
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

        EXPECT_EQ(parsed.launcher, TerminalLauncherKind::Claude);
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

}  // namespace BECore::Tests
