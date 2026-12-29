#include <BECore/Audio/AudioClip.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Resource/ResourceHandle.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/XmlResource.h>
#include <BECore/Skeleton2D/SkeletonResource.h>
#include <BECore/Terrain/HeightMapResource.h>
#include <BECore/Text/Font.h>
#include <BECore/UI/UIDocument.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <TaskSystem/TaskManager.h>

namespace BECore::Tests {

    namespace {

        struct MissingFile {
            const char* path;
            const char* typeName;
            bool (*isOfType)(const IResource& resource);
        };

        template <typename T>
        bool CastsTo(const IResource& resource) {
            return resource.Cast<T>() != nullptr;
        }

        template <typename T>
        constexpr MissingFile Missing(const char* path, const char* typeName) {
            return {path, typeName, &CastsTo<T>};
        }

        constexpr MissingFile kMissingFiles[] = {
            Missing<XmlResource>("resource_test/missing.xml", "XmlResource"),
            Missing<UIDocument>("resource_test/missing.ui.xml", "UIDocument"),
            Missing<UIDocument>("resource_test/missing.ui.html", "UIDocument"),
            Missing<MaterialResource>("resource_test/missing.material.xml", "MaterialResource"),
            Missing<SkeletonResource>("resource_test/missing.skeleton.xml", "SkeletonResource"),
            Missing<HeightMapResource>("resource_test/missing.r16", "HeightMapResource"),
            Missing<ModelResource>("resource_test/missing.glb", "ModelResource"),
            Missing<Font>("resource_test/missing.ttf", "Font"),
            Missing<AudioClip>("resource_test/missing.wav", "AudioClip"),
        };

        constexpr const char* kLoadedResourceTypes[] = {"XmlResource", "UIDocument", "HeightMapResource", "ModelResource", "SkeletonResource", "AudioClip", "Font"};

        void ExpectFailed(const ResourceHandle<IResource>& handle, const MissingFile& file) {
            ASSERT_TRUE(handle);
            EXPECT_EQ(handle->GetState(), ResourceState::Failed);
            EXPECT_EQ(handle->GetPath().ToStringView(), StringView(file.path));
            EXPECT_EQ(handle->GetTypeName().ToStringView(), StringView(file.typeName));
            EXPECT_TRUE(file.isOfType(*handle.Get()));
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
        for (const MissingFile& file : kMissingFiles) {
            SCOPED_TRACE(file.path);
            ASSERT_NO_FATAL_FAILURE(ExpectFailed(resources.Load<IResource>(file.path), file));

            resources.ClearCache();
            auto taskHandle = CoreManager::GetTaskManager().Run(resources.LoadAsync<IResource>(file.path));
            const auto result = taskHandle->GetResult();
            ASSERT_TRUE(result.has_value());
            ASSERT_NO_FATAL_FAILURE(ExpectFailed(*result, file));
        }
    }

    TEST_F(BackgroundResourceLoaderTest, TheReflectedChainOfALoadedResourceReachesIResource) {
        const TypeRegistry& registry = TypeRegistry::GetInstance();
        const TypeInfo* loaded = registry.Find("LoadedResource");
        const TypeInfo* resource = registry.Find("IResource");
        ASSERT_NE(loaded, nullptr);
        ASSERT_NE(resource, nullptr);
        EXPECT_EQ(registry.Parent(*loaded), resource);
        for (const char* name : kLoadedResourceTypes) {
            SCOPED_TRACE(name);
            const TypeInfo* info = registry.Find(name);
            ASSERT_NE(info, nullptr);
            EXPECT_EQ(registry.Parent(*info), loaded);
        }
    }

}  // namespace BECore::Tests
