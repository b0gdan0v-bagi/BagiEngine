// What the program that replaces an editor is started with, and the text its MCP tokens reach it in.

#include <BECore/Application/EditorRelaunch.h>
#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        Vector<String> Relaunched(const Vector<String>& current, const EditorRelaunch& relaunch) {
            return MakeRelaunchArguments({current.data(), current.size()}, relaunch);
        }

    }  // namespace

    TEST(EditorRelaunchTest, TheServersKeepTheirPortsAndTheWindowFlagsStay) {
        const Vector<String> current{"--headless", "--control", "--control-port=0", "--mcp", "--window=800x600", "--backend=software", "--idle-exit=60", "--own-flag=1"};

        const Vector<String> next = Relaunched(current, {.mcpPort = uint16_t{4001}, .controlPort = uint16_t{4002}});

        EXPECT_EQ(next, (Vector<String>{"--headless", "--control", "--window=800x600", "--backend=software", "--idle-exit=60", "--own-flag=1", "--editor", "--mcp", "--mcp-port=4001",
                                        "--control-port=4002"}));
    }

    TEST(EditorRelaunchTest, AProgramWithoutServersIsStartedWithoutTheirFlags) {
        // The MCP server was stopped by the person, and the API was asked for by a config, so the port flag of the start stays
        const Vector<String> current{"--mcp=true", "--mcp-port=4001", "--control-port=4002"};

        EXPECT_EQ(Relaunched(current, {}), (Vector<String>{"--control-port=4002", "--editor"}));
    }

    TEST(EditorRelaunchTest, AReplayAndARecordingEndWithTheirRun) {
        const Vector<String> current{"--play", "--replay=a.jsonl", "--replay-exit", "--record=b.jsonl", "--project=/p", "--content-overlay=/o"};

        EXPECT_EQ(Relaunched(current, {}), (Vector<String>{"--project=/p", "--content-overlay=/o", "--editor"}));
    }

    TEST(EditorRelaunchTest, AnotherProjectReplacesTheFolderAndItsOverlay) {
        const Vector<String> current{"--editor", "--project=/old", "--content-overlay=/o", "--project-name=kept"};

        EXPECT_EQ(Relaunched(current, {.projectFolder = String("/new folder")}), (Vector<String>{"--project-name=kept", "--editor", "--project=/new folder"}));
    }

    TEST(EditorRelaunchTest, ARelativePathFlagIsResolvedAgainstTheStartFolder) {
        const auto current = CurrentDirectory();
        ASSERT_TRUE(current.has_value());
        const Path start = Path(current->c_str()) / "start";
        const Path project = start / "MyApp";
        const Path overlay = start / "edits";

        const Vector<String> next = Relaunched({"--project=MyApp", "--content-overlay=./edits", "--own-flag=relative"}, {.startFolder = String(start.View())});

        EXPECT_EQ(next, (Vector<String>{Format("--project={}", project.View()), Format("--content-overlay={}", overlay.View()), "--own-flag=relative", "--editor"}));
    }

    TEST(EditorRelaunchTest, AnAbsolutePathFlagStaysAsItIs) {
        const auto current = CurrentDirectory();
        ASSERT_TRUE(current.has_value());
        const Vector<String> flags{Format("--project={}/p", *current), Format("--content-overlay={}/o", *current)};

        const Vector<String> next = Relaunched(flags, {.startFolder = String("elsewhere")});

        EXPECT_EQ(next, (Vector<String>{flags[0], flags[1], "--editor"}));
    }

    TEST(EditorRelaunchTest, TheProgramPathIsMadeAbsoluteWhenTheFileIsThere) {
        const Path folder = TestTempDirectory("EditorRelaunch");
        MakeEmptyDirectory(folder);
        WriteFile(folder / "BagiProgram.exe", "program");
        const auto before = CurrentDirectory();
        ASSERT_TRUE(before.has_value());
        ASSERT_TRUE(ChangeCurrentDirectory(folder.View()).has_value());
        const auto here = CurrentDirectory();
        const String named = AbsoluteProgramPath("BagiProgram.exe");
        const String bare = AbsoluteProgramPath("BagiProgram");
        const String missing = AbsoluteProgramPath("NotThere");
        ASSERT_TRUE(ChangeCurrentDirectory(*before).has_value());

        ASSERT_TRUE(here.has_value());
        const Path file = Path(here->c_str()) / "BagiProgram.exe";
        EXPECT_EQ(Path(named.c_str()), file);
#if defined(_WIN32)
        EXPECT_EQ(Path(bare.c_str()), file);
#else
        EXPECT_EQ(bare, "BagiProgram");
#endif
        EXPECT_EQ(missing, "NotThere");
        RemoveDirectory(folder);
    }

    TEST(EditorRelaunchTest, TheHandoverComesBackAsItWasWritten) {
        const McpHandover handover{"lasting", 7, {{"agent-2", "second"}, {"we\"ird;=name-7", "seventh"}}};

        const Optional<McpHandover> read = ReadMcpHandoverText(MakeMcpHandoverText(handover));

        const McpHandover& taken = Require(read);
        EXPECT_EQ(taken.token, "lasting");
        EXPECT_EQ(taken.lastIssued, 7u);
        ASSERT_EQ(taken.clients.size(), 2u);
        EXPECT_EQ(taken.clients[0].name, "agent-2");
        EXPECT_EQ(taken.clients[0].token, "second");
        EXPECT_EQ(taken.clients[1].name, "we\"ird;=name-7");
        EXPECT_EQ(taken.clients[1].token, "seventh");
    }

    TEST(EditorRelaunchTest, ADamagedHandoverIsIgnoredWhole) {
        const String whole = MakeMcpHandoverText({"lasting", 1, {{"agent-1", "first"}}});
        for (const StringView damaged : {StringView(), StringView("text"), StringView(whole).substr(0, whole.size() - 1), StringView("[]"), StringView("{}"),
                                         StringView(R"({"token":"","lastIssued":0,"clients":[]})"), StringView(R"({"token":"t","lastIssued":-1,"clients":[]})"),
                                         StringView(R"({"token":"t","lastIssued":0,"clients":{}})"), StringView(R"({"token":"t","lastIssued":1,"clients":[{"name":"agent-1"}]})")}) {
            EXPECT_FALSE(ReadMcpHandoverText(damaged).has_value()) << String(damaged.data(), damaged.size()).c_str();
        }
    }

}  // namespace BECore::Tests
