// What the scene catalog takes from, and leaves in, a running editor: the view shown and the node-file images.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Edit/NodeFileSync.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneCatalog.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/EngineEnvironment.h>
#include <Common/FreshText.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/ScopedShippedConfig.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kVariantScene = R"(<SceneManager><scenes>
  <scene type="Scene" name="Responsive" viewWidth="1280" viewHeight="720">
    <viewVariants><view name="Portrait" when="orientation:portrait" width="720" height="1280"/></viewVariants>
    <nodes/>
  </scene>
</scenes></SceneManager>)";

        constexpr float kOldX = 10.0f;
        constexpr float kNewX = 50.0f;

        class SceneCatalogViewTest : public ::testing::Test {
        protected:
            void SetUp() override {
                EngineEnvironment::EnsureCoreServices();
                _renderer = New<RecordingRenderer>();
                CoreManager::GetRendererManager().SetRenderer(_renderer);
            }

            void TearDown() override {
                CoreManager::GetRendererManager().SetRenderer({});
            }

            IntrusivePtr<RecordingRenderer> _renderer;
        };

        TEST_F(SceneCatalogViewTest, ANewSceneTakesTheDefaultViewSizeWhileAVariantIsShown) {
            const IntrusivePtr<SceneManager> scenes = LoadTestScenes(StringView(kVariantScene));
            scenes->Initialize();
            _renderer->width = 600.0f;
            _renderer->height = 900.0f;
            scenes->DrawAll();
            const Scene& shown = Require(scenes->GetActiveScene());
            ASSERT_FLOAT_EQ(shown.GetViewWidth(), 720.0f);

            const IntrusivePtr<Scene> scene = MakeNewScene("Child"_intern, &shown);

            EXPECT_FLOAT_EQ(scene->GetDefaultViewSize().x, 1280.0f);
            EXPECT_FLOAT_EQ(scene->GetDefaultViewSize().y, 720.0f);
        }

        class SceneCatalogReloadImagesTest : public ::testing::Test {
        protected:
            void SetUp() override {
                EngineEnvironment::EnsureCoreServices();
                // The node files are read through the engine's file system: the folder is its top layer of configs for the test
                FileSystem& engine = CoreManager::GetFileSystem();
                _engineLayers = engine.GetMountLayers(MountPoints::config);
                MakeDirectory(Path(_temp.PathOf("config")));
                ASSERT_TRUE(engine.Mount(MountPoints::config, Path(_temp.PathOf("config"))));
            }

            void TearDown() override {
                CoreManager::GetPlaySession().Reset();
                CoreManager::GetSceneEditHistory().Clear();
                EngineEnvironment::UseSceneManager({});
                FileSystem& engine = CoreManager::GetFileSystem();
                engine.Unmount(MountPoints::config);
                for (const Path& layer : _engineLayers) {
                    engine.Mount(MountPoints::config, layer);
                }
            }

            void WriteNodeFile(StringView name, float x) {
                const String path = Format("{}/nodes/{}.xml", _temp.PathOf("config"), name);
                WriteFile(Path(path), Format(R"(<node name="Item" contentVersion="{}"><components><component type="TransformComponent" x="{}"/></components></node>)", kContentVersion, x));
            }

            void WriteSceneConfig(StringView scenes) {
                const String path = _temp.PathOf("config") + "/SceneConfig.xml";
                WriteFile(Path(path), Format(R"(<SceneManager contentVersion="{}"><scenes>{}</scenes></SceneManager>)", kContentVersion, scenes));
            }

            TestTempFolder _temp{"scene_reload_images"};
            Vector<Path> _engineLayers;
        };

        TEST_F(SceneCatalogReloadImagesTest, ARefusedReloadLeavesTheChangedNodeFileToTheSync) {
            // CoreManager's images are never cleared: a name an earlier run used would answer with what that run read
            const String file = FreshText("RefusedReload");
            WriteNodeFile(file, kOldX);
            WriteSceneConfig(Format(R"(<scene type="Scene" name="Main"><nodes><node ref="nodes/{}"/></nodes></scene>)", file));
            const ScopedShippedConfig config{Path(_temp.PathOf("config"))};
            const IntrusivePtr<SceneManager> live = LoadSceneManagerFromConfig(CoreManager::GetConfigManager(), CoreManager::GetNodeFileImages());
            live->Initialize();
            EngineEnvironment::UseSceneManager(live);
            CoreManager::GetPlaySession().BeginEditing();
            const auto itemX = [&live] {
                const SceneNode& item = *Require(live->GetActiveScene()).GetRootNode().GetChildren().front();
                return Require(item.GetComponent<TransformComponent>().Get()).GetPosition2D().x;
            };
            ASSERT_FLOAT_EQ(itemX(), kOldX);

            WriteNodeFile(file, kNewX);
            WriteSceneConfig("");
            CoreManager::GetConfigManager().TakeInFile("config/SceneConfig.xml");

            ASSERT_FALSE(ReloadScenesFromConfig(*live));
            EXPECT_FLOAT_EQ(itemX(), kOldX);
            EXPECT_EQ(CoreManager::GetNodeFileSync().Apply(), 1u);
            EXPECT_FLOAT_EQ(itemX(), kNewX);
        }

    }  // namespace

}  // namespace BECore::Tests
