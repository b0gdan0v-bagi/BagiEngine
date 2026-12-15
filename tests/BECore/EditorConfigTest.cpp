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

    TEST_F(EditorConfigTest, AProductsFileSetsTheLayout) {
        WriteFile(_directory / "EditorConfig.xml", R"(<?xml version="1.0"?><root layout="Chat" />)");
        const ScopedShippedConfig product(_directory);

        EXPECT_EQ(ReadEditorConfig().layout, EditorLayoutChoice::Chat);
    }

    TEST_F(EditorConfigTest, AFileThatStillSaysAgentAutoConnectLoads) {
        WriteFile(_directory / "EditorConfig.xml", R"(<?xml version="1.0"?><root layout="Phone" agentAutoConnect="true" />)");
        const ScopedShippedConfig product(_directory);

        EXPECT_EQ(ReadEditorConfig().layout, EditorLayoutChoice::Phone);
    }

    TEST_F(EditorConfigTest, AProductWithoutAFileGetsTheDefaults) {
        const ScopedShippedConfig product(_directory);

        const EditorConfig config = ReadEditorConfig();

        EXPECT_EQ(config.layout, EditorLayoutChoice::Auto);
    }

    TEST_F(EditorConfigTest, TheEnginesOwnFileLeavesTheLayoutToTheBuild) {
        const ScopedShippedConfig engine(Path(__FILE__).Parent().Parent().Parent() / "config");

        const EditorConfig config = ReadEditorConfig();

        EXPECT_EQ(config.layout, EditorLayoutChoice::Auto);
    }

}  // namespace BECore::Tests
