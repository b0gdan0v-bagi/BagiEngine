// `terminal.json` of the editor's user folder: the launcher the "+" starts.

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

}  // namespace BECore::Tests
