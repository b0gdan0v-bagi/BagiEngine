#include <BECore/FileSystem/FileSystem.h>
#include <Common/MachineProbes.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <Widgets/ArtGen/ArtGenLaunch.h>
#include <Widgets/EditorLayout/EngineTools.h>
#include <Widgets/Export/ExportLaunch.h>
#include <Widgets/Todo/TodoWorkersSource.h>
#include <chrono>
#include <gtest/gtest.h>
#include <thread>

namespace BECore::Tests {

    TEST(ArtGenLaunchTest, TheBridgeIsFoundInTheFirstRootThatHasIt) {
        const Path base = TestTempDirectory("artgen_launch");
        const Path engine = base / "engine";
        const Path game = base / "game";
        MakeDirectory(engine / "config");
        MakeDirectory(game / "config");
        FileSystem files;
        files.AddContentRoot(engine);
        files.AddContentRoot(game);
        EXPECT_FALSE(FindArtGenBridge(files).has_value());

        const Path script = engine / "tools" / "artgen" / "artgen_bridge.py";
        WriteFile(script, "");
        const auto found = FindArtGenBridge(files);
        ASSERT_TRUE(found.has_value());
        EXPECT_EQ(*found, script);
        RemoveDirectory(base);
    }

    TEST(ArtGenLaunchTest, TheBridgeIsFoundUnderANonAsciiRootAndAFolderOfThatNameIsNoScript) {
        const Path base = TestTempDirectory("artgen_launch_utf8");
        RemoveDirectory(base);
        const Path engine = base / "caf\xC3\xA9";
        const Path game = base / "game";
        MakeDirectory(engine / "config");
        MakeDirectory(game / "config");
        MakeDirectory(game / "tools" / "artgen" / "artgen_bridge.py");
        FileSystem files;
        files.AddContentRoot(game);
        files.AddContentRoot(engine);
        EXPECT_FALSE(FindArtGenBridge(files).has_value());

        const Path script = engine / "tools" / "artgen" / "artgen_bridge.py";
        WriteFile(script, "");
        const auto found = FindArtGenBridge(files);
        ASSERT_TRUE(found.has_value());
        EXPECT_EQ(*found, script);
        RemoveDirectory(base);
    }

    // A project may come from somebody else, and these files are run as code
    TEST(ArtGenLaunchTest, NoToolIsTakenFromTheProjectOrTheOverlay) {
        const TestTempFolder folder("artgen_launch_project");
        const Path program = folder.Root() / "engine";
        const Path project = folder.Root() / "project";
        const Path overlay = folder.Root() / "overlay";
        const auto plantTools = [](const Path& root) {
            WriteFile(root / kArtGenBridgeScript, "");
            WriteFile(root / kExportScript, "");
            WriteFile(root / kTodoWorkersScript, "");
            MakeDirectory(root / kArtGenEngineFolder / "workflows");
        };
        MakeDirectory(program / "config");
        plantTools(project);
        plantTools(overlay);
        FileSystem files;
        files.AddContentRoot(program);
        ASSERT_TRUE(files.SetContentOverlay(overlay).has_value());
        ASSERT_TRUE(files.SetProjectFolder(project).has_value());
        files.Initialize();

        EXPECT_FALSE(FindArtGenBridge(files).has_value());
        EXPECT_FALSE(FindProgramScript(files, kExportScript).has_value());
        EXPECT_TRUE(FindArtGenEngineFolder(files).Empty());
        EXPECT_FALSE(MakeDesktopTodoWorkersSource(files)->IsAvailable());

        plantTools(program);
        EXPECT_EQ(Require(FindArtGenBridge(files)), program / kArtGenBridgeScript);
        EXPECT_EQ(Require(FindProgramScript(files, kExportScript)), program / kExportScript);
        EXPECT_EQ(FindArtGenEngineFolder(files), program / kArtGenEngineFolder);
        EXPECT_TRUE(MakeDesktopTodoWorkersSource(files)->IsAvailable());
    }

    TEST(ArtGenLaunchTest, TheBridgeIsToldThePortAndToLeaveWithTheEditor) {
        const Vector<String> arguments = BuildBridgeLaunch("python3", "/e/tools/artgen/artgen_bridge.py", 8765, "/u/artgen-bridge.log");
        ASSERT_EQ(arguments.size(), 7u);
        EXPECT_EQ(arguments[0], "python3");
        EXPECT_EQ(arguments[1], "/e/tools/artgen/artgen_bridge.py");
        EXPECT_EQ(arguments[2], "--port");
        EXPECT_EQ(arguments[3], "8765");
        EXPECT_EQ(arguments[4], "--exit-with-editor");
        EXPECT_EQ(arguments[5], "--log");
        EXPECT_EQ(arguments[6], "/u/artgen-bridge.log");
        EXPECT_FALSE(EnginePython().empty());
    }

    // An unattended run that could not make its folder has no user folder: a log name alone would land in the working directory
    TEST(ArtGenLaunchTest, WithoutAUserFolderTheBridgeWritesNoLog) {
        EXPECT_TRUE(ArtGenBridgeLogPath(Path()).Empty());
        EXPECT_EQ(ArtGenBridgeLogPath(Path("/u")), Path("/u/artgen-bridge.log"));
        const Vector<String> arguments = BuildBridgeLaunch("python3", "/e/bridge.py", 8765, "");
        ASSERT_EQ(arguments.size(), 5u);
        EXPECT_EQ(arguments.back(), "--exit-with-editor");
    }

    TEST(ArtGenLaunchTest, TheBridgeIsToldTheProgramThatJudgesModels) {
        const Vector<String> arguments = BuildBridgeLaunch("python3", "/e/bridge.py", 8765, "/u/log", "/g/bin/Chess");
        ASSERT_GE(arguments.size(), 2u);
        EXPECT_EQ(arguments[arguments.size() - 2], "--engine");
        EXPECT_EQ(arguments.back(), "/g/bin/Chess");
    }

    // The real start: in the background, without the standard streams of the editor (one started from the desktop has none), and the script
    // gets its arguments. A stand-in script writes them to the log path it was given.
    TEST(ArtGenLaunchTest, TheBridgeStartsInTheBackgroundAndGetsItsArguments) {
        if (!HasEnginePython()) {
            GTEST_SKIP() << kNoEnginePythonSkip;
        }
        const Path base = TestTempDirectory("artgen_launch_run");
        MakeDirectory(base);
        const Path script = base / "artgen_bridge.py";
        const Path log = base / "bridge.log";
        WriteFile(script, "import sys\nopen(sys.argv[sys.argv.index('--log') + 1], 'w').write(' '.join(sys.argv[1:]))\n");

        String error;
        ASSERT_TRUE(LaunchArtGenBridge(script, 8765, log, error)) << error.c_str();
        ASSERT_TRUE(WaitUntil([&] { return PathExists(log); })) << "the stand-in bridge did not run in " << kWaitLimit.count() << " s";
        String written;
        WaitUntil([&] {
            written = ReadFile(log);
            return written.find("--exit-with-editor") != String::npos;
        });
        EXPECT_NE(written.find("--port 8765 --exit-with-editor --log"), String::npos) << written.c_str();
        RemoveDirectory(base);
    }

}  // namespace BECore::Tests
