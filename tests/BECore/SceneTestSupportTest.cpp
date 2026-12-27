#include <Common/EngineEnvironment.h>
#include <Common/SceneTestSupport.h>
#include <gtest/gtest-spi.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class SceneTestSupportTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }
        };

        TEST_F(SceneTestSupportTest, AMisspeltAttributeFailsTheCase) {
            EXPECT_NONFATAL_FAILURE(
                { const auto scenes = LoadTestScenes(SceneConfigText(R"(<node name="A"><components><component type="TransformComponent" rotaton="45"/></components></node>)")); }, "rotaton");
        }

        TEST_F(SceneTestSupportTest, AGoodSceneLoadsWithNoFailure) {
            const auto scenes = LoadTestScenes(SceneConfigText(R"(<node name="A"><components><component type="TransformComponent" x="4"/></components></node>)"));
            Scene* const main = scenes->GetSceneByName("Main"_intern);
            ASSERT_NE(main, nullptr);
            EXPECT_NE(FindNodeBelow(main->GetRootNode(), "A"), nullptr);
        }

    }  // namespace

}  // namespace BECore::Tests
