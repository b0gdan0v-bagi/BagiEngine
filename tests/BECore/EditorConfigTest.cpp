// What a product says about the start of its editor, read through the config layers.

#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/ScopedShippedConfig.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorConfig.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class EditorConfigTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _directory = TestTempDirectory("EditorConfig");
                MakeEmptyDirectory(_directory);
            }

            void TearDown() override {
                RemoveDirectory(_directory);
            }

            Path _directory;
        };

    }  // namespace

    TEST_F(EditorConfigTest, AProductsFileSetsTheLayoutAndTheWorkspaceOfAFirstStart) {
        WriteFile(_directory / "EditorConfig.xml", R"(<?xml version="1.0"?><root layout="Phone" workspace="Agents" />)");
        const ScopedShippedConfig product(_directory);

        const EditorConfig config = ReadEditorConfig();

        EXPECT_EQ(config.layout, EditorLayoutChoice::Phone);
        EXPECT_EQ(config.workspace.ToStringView(), "Agents");
    }

    TEST_F(EditorConfigTest, AFileThatStillSaysTheChatLayoutOrAgentAutoConnectLoadsWithTheDefaults) {
        WriteFile(_directory / "EditorConfig.xml", R"(<?xml version="1.0"?><root layout="Chat" agentAutoConnect="true" />)");
        const ScopedShippedConfig product(_directory);

        const EditorConfig config = ReadEditorConfig();

        EXPECT_EQ(config.layout, EditorLayoutChoice::Auto);
        EXPECT_EQ(config.workspace.ToStringView(), "Scene");
    }

    TEST_F(EditorConfigTest, AProductWithoutAFileGetsTheDefaults) {
        const ScopedShippedConfig product(_directory);

        const EditorConfig config = ReadEditorConfig();

        EXPECT_EQ(config.layout, EditorLayoutChoice::Auto);
        EXPECT_EQ(config.workspace.ToStringView(), "Scene");
    }

    TEST_F(EditorConfigTest, TheWorkspaceOfAFirstStartMayBeOneTheAppDeclares) {
        WriteFile(_directory / "EditorConfig.xml", R"(<?xml version="1.0"?><root workspace="Lab" />)");
        WriteFile(_directory / "EditorWorkspaces.xml", R"(<?xml version="1.0"?><root><workspaces><item name="Lab"/></workspaces></root>)");
        const ScopedShippedConfig product(_directory);

        const WorkspaceId workspace = FindConfiguredWorkspace(ReadEditorConfig(), ReadWorkspaceCatalog());

        EXPECT_EQ(workspace.name.ToStringView(), "Lab");
    }

    TEST_F(EditorConfigTest, AWorkspaceNobodyHasIsOneWarningAndScene) {
        WriteFile(_directory / "EditorConfig.xml", R"(<?xml version="1.0"?><root workspace="Lab" />)");
        const ScopedShippedConfig product(_directory);
        const LogRecorder log;

        const WorkspaceId workspace = FindConfiguredWorkspace(ReadEditorConfig(), ReadWorkspaceCatalog());
        LogEvent::Flush();

        EXPECT_EQ(workspace, EditorWorkspace::Scene);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"EditorConfig", "Lab"}), 1u);
    }

    TEST_F(EditorConfigTest, TheEnginesOwnFileLeavesTheLayoutToTheBuild) {
        const ScopedShippedConfig engine(Path(__FILE__).Parent().Parent().Parent() / "config");

        const EditorConfig config = ReadEditorConfig();

        EXPECT_EQ(config.layout, EditorLayoutChoice::Auto);
        EXPECT_EQ(config.workspace.ToStringView(), "Scene");
    }

}  // namespace BECore::Tests
