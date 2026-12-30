#include <BECore/Utils/ToolProcess.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <SDL3/SDL_stdinc.h>
#include <Widgets/Console/EditorLauncher.h>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef RemoveDirectory  // the macro of the header would rename the engine's function
#endif

namespace BECore::Tests {

    namespace {

#if !defined(_WIN32)
        constexpr const char* kNoCurrentDirectoryVariable = "NoDefaultCurrentDirectoryInExePath";
#endif

        // The arguments joined with '|', or "<none>" when there is no launch
        String Build(StringView launchTemplate, StringView file, uint32_t line = 42) {
            const Optional<Vector<String>> arguments = BuildEditorLaunch(launchTemplate, file, line);
            if (!arguments) {
                return "<none>";
            }
            String joined;
            for (const String& argument : *arguments) {
                if (!joined.empty()) {
                    joined += "|";
                }
                joined += argument;
            }
            return joined;
        }

        size_t CountOf(StringView launchTemplate, StringView file) {
            const Optional<Vector<String>> arguments = BuildEditorLaunch(launchTemplate, file, 1);
            return arguments ? arguments->size() : 0;
        }

    }  // namespace

    TEST(EditorLauncherTest, TheUsualTemplateGivesTheProgramTheSwitchAndFileWithLine) {
        EXPECT_EQ(Build("code -g {file}:{line}", "C:\\x\\y.cpp"), "code|-g|C:\\x\\y.cpp:42");
    }

    TEST(EditorLauncherTest, APathWithSpacesStaysOneArgument) {
        EXPECT_EQ(Build("code -g {file}:{line}", "C:\\My Project\\a b.cpp"), "code|-g|C:\\My Project\\a b.cpp:42");
        EXPECT_EQ(CountOf("code -g {file}:{line}", "C:\\My Project\\a b.cpp"), 3u);
    }

    TEST(EditorLauncherTest, ShellCharactersAndQuotesOfThePathAreNotInterpreted) {
        for (const char* path : {"/tmp/a\"b.cpp", "/tmp/a;b.cpp", "/tmp/a&b.cpp", "/tmp/$(x).cpp", "/tmp/a b\" c.cpp", "/tmp/{line}.cpp"}) {
            const Optional<Vector<String>> arguments = BuildEditorLaunch("editor {file}", path, 7);
            ASSERT_TRUE(arguments.has_value()) << path;
            ASSERT_EQ(arguments->size(), 2u) << path;
            EXPECT_EQ((*arguments)[1], path);
        }
    }

    TEST(EditorLauncherTest, QuotesKeepAWordOfTheTemplateTogether) {
        EXPECT_EQ(Build("\"C:\\Program Files\\Code\\code.exe\" -g {file}:{line}", "C:\\x.cpp"), "C:\\Program Files\\Code\\code.exe|-g|C:\\x.cpp:42");
        EXPECT_EQ(Build("editor \"--open={file}\"", "/a b"), "editor|--open=/a b");
    }

    TEST(EditorLauncherTest, TheTokensAreReplacedEverywhereInAnArgument) {
        EXPECT_EQ(Build("diff {file} {file}:{line}", "/a.cpp", 3), "diff|/a.cpp|/a.cpp:3");
        EXPECT_EQ(Build("e {line}{line}", "/a.cpp", 5), "e|55");
    }

    TEST(EditorLauncherTest, ATemplateWithoutALineTokenGetsNoLine) {
        EXPECT_EQ(Build("notepad {file}", "C:\\a.cpp"), "notepad|C:\\a.cpp");
    }

    TEST(EditorLauncherTest, ATemplateThatIsOnlyTheFileIsAProgramToRun) {
        EXPECT_EQ(Build("{file}", "/bin/tool"), "/bin/tool");
    }

    TEST(EditorLauncherTest, AnEmptyOrBlankTemplateGivesNothing) {
        EXPECT_EQ(Build("", "/a"), "<none>");
        EXPECT_EQ(Build("   \t ", "/a"), "<none>");
    }

    TEST(EditorLauncherTest, AnUnterminatedOrMisplacedQuoteIsAnError) {
        EXPECT_EQ(Build("code \"-g {file}", "/a"), "<none>");
        EXPECT_EQ(Build("co\"de -g {file}", "/a"), "<none>");
        EXPECT_EQ(Build("\"code\"x {file}", "/a"), "<none>");
    }

    TEST(EditorLauncherTest, FileUrlOfEncodesWhatIsNotUnreserved) {
        EXPECT_EQ(FileUrlOf("D:\\a b\\x.cpp"), "file:///D:/a%20b/x.cpp");
        EXPECT_EQ(FileUrlOf("D:/a/x.cpp"), "file:///D:/a/x.cpp");
        EXPECT_EQ(FileUrlOf("/home/me/x.cpp"), "file:///home/me/x.cpp");
        EXPECT_EQ(FileUrlOf("/a#b%c.cpp"), "file:///a%23b%25c.cpp");
        EXPECT_EQ(FileUrlOf("/\xC3\xA9.cpp"), "file:///%C3%A9.cpp");
        EXPECT_EQ(FileUrlOf("/a-b_c.d~e"), "file:///a-b_c.d~e");
    }

    TEST(EditorLauncherTest, ASiteIsOpenableOnlyForAnExistingAbsolutePath) {
        const String missing((TestTempPath("BagiEditorLauncherMissing") / "nothing.cpp").View());
        OpenableSiteCache cache;
        EXPECT_FALSE(cache.IsOpenable(nullptr));
        EXPECT_FALSE(cache.IsOpenable("relative/path.cpp"));
        EXPECT_FALSE(cache.IsOpenable(missing.c_str()));

        const char* thisFile = __FILE__;
        if (Path(thisFile).IsAbsolute() && PathExists(thisFile)) {
            EXPECT_TRUE(cache.IsOpenable(thisFile));
        }
    }

    TEST(EditorLauncherTest, TheAnswerForASiteIsAskedOfTheDiskOnce) {
        const Path folder(TestTempPath("BagiEditorLauncherSite"));
        const String site((folder / "site.cpp").View());
        WriteFile(folder / "site.cpp", "x");
        OpenableSiteCache cache;
        EXPECT_TRUE(cache.IsOpenable(site.c_str()));
        RemoveDirectory(folder);
        EXPECT_TRUE(cache.IsOpenable(site.c_str()));
    }

    TEST(EditorLauncherTest, ASiteUnderANonAsciiFolderIsOpenable) {
        const Path folder = TestTempPath("BagiEditorLauncherUtf8") / "caf\xC3\xA9";
        WriteFile(folder / "site.cpp", "x");
        const String site((folder / "site.cpp").View());
        const String missing((folder / "nothing.cpp").View());
        OpenableSiteCache cache;
        EXPECT_TRUE(cache.IsOpenable(site.c_str()));
        EXPECT_FALSE(cache.IsOpenable(missing.c_str()));
        RemoveDirectory(folder.Parent());
    }

#if !defined(_WIN32)
    TEST(EditorLauncherTest, TheStartedProgramDoesNotSearchItsWorkingFolderForPrograms) {
        const Path written = TestTempPath("BagiEditorLauncherEnvironment");
        String error;
        // This process may have the variable already, and the program would inherit it
        const Optional<String> inherited = TakeEnvironmentVariable(kNoCurrentDirectoryVariable);
        ASSERT_TRUE(LaunchEditor("/bin/sh -c \"printenv NoDefaultCurrentDirectoryInExePath >$0\" {file}", written.CStr(), 1, error)) << error.c_str();
        EXPECT_TRUE(WaitUntil([&] { return PathExists(written) && ReadFile(written) == "1\n"; }));
        RemoveFileIfPresent(written);
        if (inherited) {
            SDL_setenv_unsafe(kNoCurrentDirectoryVariable, inherited->c_str(), 1);
        }
    }
#endif

#if defined(_WIN32)
    // An editor started from the desktop has no standard handles to hand over
    TEST(EditorLauncherTest, TheProgramStartsWhenThisOneHasNoStandardOutput) {
        const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
        SetStdHandle(STD_OUTPUT_HANDLE, nullptr);
        String error;
        const bool started = LaunchEditor("cmd /c exit 0 {file}", "C:\\x.cpp", 1, error);
        SetStdHandle(STD_OUTPUT_HANDLE, output);
        EXPECT_TRUE(started) << error.c_str();
    }
#endif

}  // namespace BECore::Tests
