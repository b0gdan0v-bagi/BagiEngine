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

    TEST_F(EditorConfigTest, AProductsFileSetsTheLayoutAndTheAutoConnect) {
        WriteFile(_directory / "EditorConfig.xml", R"(<?xml version="1.0"?><root layout="Chat" agentAutoConnect="true" />)");
        const ScopedShippedConfig product(_directory);

        const EditorConfig config = ReadEditorConfig();

        EXPECT_EQ(config.layout, EditorLayoutChoice::Chat);
        EXPECT_TRUE(config.agentAutoConnect);
    }

    TEST_F(EditorConfigTest, AFileWithoutTheAutoConnectLeavesItOff) {
        WriteFile(_directory / "EditorConfig.xml", R"(<?xml version="1.0"?><root layout="Phone" />)");
        const ScopedShippedConfig product(_directory);

        const EditorConfig config = ReadEditorConfig();

        EXPECT_EQ(config.layout, EditorLayoutChoice::Phone);
        EXPECT_FALSE(config.agentAutoConnect);
    }

    TEST_F(EditorConfigTest, AProductWithoutAFileGetsTheDefaults) {
        const ScopedShippedConfig product(_directory);

        const EditorConfig config = ReadEditorConfig();

        EXPECT_EQ(config.layout, EditorLayoutChoice::Auto);
        EXPECT_FALSE(config.agentAutoConnect);
    }

    TEST_F(EditorConfigTest, TheEnginesOwnFileDoesNotConnectTheAgent) {
        const ScopedShippedConfig engine(Path(__FILE__).Parent().Parent().Parent() / "config");

        const EditorConfig config = ReadEditorConfig();

        EXPECT_EQ(config.layout, EditorLayoutChoice::Auto);
        EXPECT_FALSE(config.agentAutoConnect);
    }

}  // namespace BECore::Tests
