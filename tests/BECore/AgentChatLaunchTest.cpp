#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <Widgets/AgentChat/AgentChatLaunch.h>
#include <Widgets/EditorLayout/EngineTools.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    TEST(AgentChatLaunchTest, TheSidecarIsFoundInTheFirstRootThatHasItAndAFolderOfThatNameIsNoScript) {
        const Path base = TestTempDirectory("agentchat_launch");
        RemoveDirectory(base);
        const Path engine = base / "caf\xC3\xA9";
        const Path game = base / "game";
        MakeDirectory(engine / "config");
        MakeDirectory(game / "config");
        MakeDirectory(game / "tools" / "agentchat" / "agentchat_bridge.py");
        const Vector<Path> layers{game / "config", engine / "config"};
        EXPECT_FALSE(FindAgentChatBridge(layers).has_value());

        const Path script = engine / "tools" / "agentchat" / "agentchat_bridge.py";
        WriteFile(script, "");
        const auto found = FindAgentChatBridge(layers);
        ASSERT_TRUE(found.has_value());
        EXPECT_EQ(*found, script);
        RemoveDirectory(base);
    }

    // The real start: in the background, and the script gets the port, the editor's exit and its log. A stand-in script writes its arguments to the log path.
    TEST(AgentChatLaunchTest, TheSidecarStartsInTheBackgroundAndGetsItsArguments) {
        const Path base = TestTempDirectory("agentchat_launch_run");
        MakeDirectory(base);
        const Path script = base / "agentchat_bridge.py";
        const Path log = base / "bridge.log";
        WriteFile(script, "import sys\nopen(sys.argv[sys.argv.index('--log') + 1], 'w').write(' '.join(sys.argv[1:]))\n");

        String error;
        if (!LaunchAgentChatBridge(script, 8765, log, error)) {
            GTEST_SKIP() << "no " << EnginePython().c_str() << " to run: " << error.c_str();
        }
        ASSERT_TRUE(WaitUntil([&] { return PathExists(log); })) << "the stand-in sidecar did not run in " << kWaitLimit.count() << " s";
        String written;
        WaitUntil([&] {
            written = ReadFile(log);
            return written.find("--exit-with-editor") != String::npos;
        });
        EXPECT_NE(written.find("--port 8765 --exit-with-editor --log"), String::npos) << written.c_str();
        RemoveDirectory(base);
    }

}  // namespace BECore::Tests
