// What a Terminal tab can run: the keys of `terminal.json`, which programs are there and the arguments of each.

#include <Common/Printers.h>
#include <Widgets/Terminal/TerminalLaunchers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        Optional<String> FindNothing(StringView) {
            return std::nullopt;
        }

        const TerminalLauncherInfo& InfoOf(const Vector<TerminalLauncherInfo>& infos, TerminalLauncherKind kind) {
            for (const TerminalLauncherInfo& info : infos) {
                if (info.kind == kind) {
                    return info;
                }
            }
            ADD_FAILURE() << "no entry for the kind";
            return infos.front();
        }

    }  // namespace

    TEST(TerminalLaunchersTest, EachKindHasAStableKeyThatReadsBack) {
        EXPECT_EQ(GetTerminalLauncherKey(TerminalLauncherKind::Shell), "shell");
        EXPECT_EQ(GetTerminalLauncherKey(TerminalLauncherKind::Claude), "claude");
        EXPECT_EQ(GetTerminalLauncherKey(TerminalLauncherKind::OpenCode), "opencode");
        EXPECT_EQ(GetTerminalLauncherKey(TerminalLauncherKind::Gemini), "gemini");
        for (const TerminalLauncherKind kind : EnumUtils<TerminalLauncherKind>::Values()) {
            const Optional<TerminalLauncherKind> back = FindTerminalLauncherByKey(GetTerminalLauncherKey(kind));
            ASSERT_TRUE(back);
            EXPECT_EQ(*back, kind);
        }
        EXPECT_FALSE(FindTerminalLauncherByKey("Claude"));
        EXPECT_FALSE(FindTerminalLauncherByKey(""));
    }

    TEST(TerminalLaunchersTest, TheShellIsAlwaysAvailableAndAnAgentNamesItsProgramWhenMissing) {
        const Vector<TerminalLauncherInfo> infos = DescribeTerminalLaunchers(FindNothing);
        ASSERT_EQ(infos.size(), EnumUtils<TerminalLauncherKind>::Count());
        EXPECT_TRUE(InfoOf(infos, TerminalLauncherKind::Shell).available);
        EXPECT_TRUE(InfoOf(infos, TerminalLauncherKind::Shell).whyNot.empty());
        EXPECT_FALSE(InfoOf(infos, TerminalLauncherKind::Claude).available);
        EXPECT_EQ(InfoOf(infos, TerminalLauncherKind::Claude).whyNot, "claude was not found on PATH");
        EXPECT_EQ(InfoOf(infos, TerminalLauncherKind::OpenCode).whyNot, "opencode was not found on PATH");
        EXPECT_EQ(InfoOf(infos, TerminalLauncherKind::Gemini).whyNot, "gemini was not found on PATH");
    }

    TEST(TerminalLaunchersTest, TheFinderIsAskedForTheProgramOfEachAgent) {
        Vector<String> asked;
        const Vector<TerminalLauncherInfo> infos = DescribeTerminalLaunchers([&asked](StringView name) -> Optional<String> {
            asked.emplace_back(name);
            return name == "claude" ? Optional<String>(String("/usr/bin/claude")) : std::nullopt;
        });
        EXPECT_EQ(asked, (Vector<String>{String("claude"), String("opencode"), String("gemini")}));
        EXPECT_TRUE(InfoOf(infos, TerminalLauncherKind::Claude).available);
        EXPECT_FALSE(InfoOf(infos, TerminalLauncherKind::OpenCode).available);
    }

    TEST(TerminalLaunchersTest, ShellIsALoginShell) {
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::Shell, "/bin/bash"), (Vector<String>{String("/bin/bash"), String("-l")}));
    }

    TEST(TerminalLaunchersTest, AnAgentRunsInsideTheLoginShellAsOneArgument) {
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::Claude, "/bin/zsh"), (Vector<String>{String("/bin/zsh"), String("-l"), String("-i"), String("-c"), String("exec claude")}));
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::Gemini, "/bin/bash").back(), "exec gemini");
    }

    TEST(TerminalLaunchersTest, AnEmptyShellPathIsTheFallback) {
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::Shell, "").front(), "/bin/zsh");
        EXPECT_EQ(MakeLauncherArguments(TerminalLauncherKind::OpenCode, "").front(), "/bin/zsh");
    }

}  // namespace BECore::Tests
