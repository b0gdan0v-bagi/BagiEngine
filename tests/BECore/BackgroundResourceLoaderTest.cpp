#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceHandle.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <TaskSystem/TaskManager.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kMissingFiles[] = {
            "resource_test/missing.xml", "resource_test/missing.ui.xml", "resource_test/missing.ui.html", "resource_test/missing.material.xml", "resource_test/missing.skeleton.xml",
            "resource_test/missing.r16", "resource_test/missing.glb",    "resource_test/missing.ttf",     "resource_test/missing.wav",
        };

        void ExpectFailed(const ResourceHandle<IResource>& handle, StringView path) {
            ASSERT_TRUE(handle);
            EXPECT_EQ(handle->GetState(), ResourceState::Failed);
            EXPECT_EQ(handle->GetPath().ToStringView(), path);
        }

    }  // namespace

    class BackgroundResourceLoaderTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetResourceManager().ClearCache();
        }

        void TearDown() override {
            CoreManager::GetResourceManager().ClearCache();
        }
    };

    TEST_F(BackgroundResourceLoaderTest, EveryLoaderGivesAFailedResourceForAMissingFileInBothForms) {
        auto& resources = CoreManager::GetResourceManager();
        for (const char* path : kMissingFiles) {
            SCOPED_TRACE(path);
            ASSERT_NO_FATAL_FAILURE(ExpectFailed(resources.Load<IResource>(path), path));

            resources.ClearCache();
            auto taskHandle = CoreManager::GetTaskManager().Run(resources.LoadAsync<IResource>(path));
            const auto result = taskHandle->GetResult();
            ASSERT_TRUE(result.has_value());
            ASSERT_NO_FATAL_FAILURE(ExpectFailed(*result, path));
        }
    }

}  // namespace BECore::Tests
