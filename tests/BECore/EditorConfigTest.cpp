// What a product says about the start of its editor, read through the config layers.

#include <Common/EngineEnvironment.h>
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
        EXPECT_EQ(config.workspace, EditorWorkspace::Agents);
    }

    TEST_F(EditorConfigTest, AFileThatStillSaysTheChatLayoutOrAgentAutoConnectLoadsWithTheDefaults) {
        WriteFile(_directory / "EditorConfig.xml", R"(<?xml version="1.0"?><root layout="Chat" agentAutoConnect="true" />)");
        const ScopedShippedConfig product(_directory);

        const EditorConfig config = ReadEditorConfig();

        EXPECT_EQ(config.layout, EditorLayoutChoice::Auto);
        EXPECT_EQ(config.workspace, EditorWorkspace::Scene);
    }

    TEST_F(EditorConfigTest, AProductWithoutAFileGetsTheDefaults) {
        const ScopedShippedConfig product(_directory);

        const EditorConfig config = ReadEditorConfig();

        EXPECT_EQ(config.layout, EditorLayoutChoice::Auto);
        EXPECT_EQ(config.workspace, EditorWorkspace::Scene);
    }

    TEST_F(EditorConfigTest, TheEnginesOwnFileLeavesTheLayoutToTheBuild) {
        const ScopedShippedConfig engine(Path(__FILE__).Parent().Parent().Parent() / "config");

        const EditorConfig config = ReadEditorConfig();

        EXPECT_EQ(config.layout, EditorLayoutChoice::Auto);
        EXPECT_EQ(config.workspace, EditorWorkspace::Scene);
    }

}  // namespace BECore::Tests
