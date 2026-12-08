#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <TaskSystem/TaskManager.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kSampleMount = "test_models";
        constexpr const char* kBrokenMount = "test_broken_models";
        constexpr const char* kSample = "test_models/sample_rig.glb";

    }  // namespace

    /// Needs FileSystem, ResourceManager and TaskManager; the folder of the sample model is mounted read-only
    class ModelLoaderTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetResourceManager().ClearCache();
            ASSERT_TRUE(CoreManager::GetFileSystem().Mount(PoolString::Intern(kSampleMount), AbsoluteNormalPath(Path(__FILE__).Parent() / "ModelData")));
        }

        void TearDown() override {
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetFileSystem().Unmount(PoolString::Intern(kSampleMount));
            CoreManager::GetFileSystem().Unmount(PoolString::Intern(kBrokenMount));
        }
    };

    TEST_F(ModelLoaderTest, AGlbFileLoadsAsAModelAndIsCachedByItsPath) {
        const auto model = CoreManager::GetResourceManager().Load<ModelResource>(kSample);
        ASSERT_TRUE(model);
        ASSERT_EQ(model->GetState(), ResourceState::Loaded);
        EXPECT_EQ(model->GetData().skins.size(), 1u);
        EXPECT_EQ(model->GetData().clips.size(), 2u);
        EXPECT_EQ(model->GetPath(), PoolString::Intern(kSample));
        EXPECT_EQ(model->GetTypeName(), "ModelResource"_intern);
        EXPECT_EQ(CoreManager::GetResourceManager().Load<ModelResource>(kSample).Get(), model.Get());
    }

    TEST_F(ModelLoaderTest, AModelLoadsInTheBackground) {
        const auto task = CoreManager::GetTaskManager().Run(CoreManager::GetResourceManager().LoadAsync<ModelResource>(kSample));
        const auto model = task->GetResult();

        ASSERT_TRUE(model.has_value());
        ASSERT_TRUE(*model);
        ASSERT_EQ((*model)->GetState(), ResourceState::Loaded);
        EXPECT_EQ((*model)->GetData().skins.size(), 1u);
    }

    TEST_F(ModelLoaderTest, ABrokenOrAMissingFileIsAFailedModelAndOneLogLine) {
        const TestTempFolder folder("bagi_model_loader");
        folder.Write("broken.glb", "glTF, but not really");
        ASSERT_TRUE(CoreManager::GetFileSystem().Mount(PoolString::Intern(kBrokenMount), Path(folder.PathOf(""))));

        for (const char* name : {"broken.glb", "missing.glb"}) {
            const LogRecorder log;
            const auto model = CoreManager::GetResourceManager().Load<ModelResource>(Format("{}/{}", kBrokenMount, name));
            LogEvent::Flush();

            ASSERT_TRUE(model) << name;
            EXPECT_EQ(model->GetState(), ResourceState::Failed) << name;
            EXPECT_TRUE(model->GetData().nodes.empty()) << name;
            EXPECT_EQ(log.Count(LogLevel::Error, {name}), 1u) << name;
        }
    }

}  // namespace BECore::Tests
