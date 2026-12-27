#pragma once

#include <Apps/AppManager.h>
#include <BECore/Application/CommandLine.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Time/Time.h>
#include <Common/EngineEnvironment.h>
#include <Common/RecordingRenderer.h>
#include <Common/SceneTestSupport.h>
#include <Stress/Components/StressStateComponent.h>
#include <Stress/StressGame.h>
#include <gtest/gtest.h>

namespace BECore::Stress::Tests {

    /**
     * The shipped scene file of BagiStress in a scene manager on a RecordingRenderer, with the StressGame active: the setup of the tests of the
     * scene components. StartGame() takes the flags of the command line (`--stress-scene=entities` opens that scene).
     */
    class StressSceneFixture : public ::testing::Test {
    protected:
        static constexpr double kFrame = 1.0 / 32.0;  // a power of two: the sums of frame times are exact

        static void SetUpTestSuite() {
            BECore::Tests::EngineEnvironment::EnsureCoreServices();
        }

        /// A shipped config of the app, from the source tree: the app's own content is not mounted in the test environment. Not through `__FILE__`, which
        /// is relative to the build folder under a ccache base_dir, and the benchmarks run the executable from the repository root
        static Path ShippedConfig(const char* name) {
            return Path(BagiContentRoots::kEngine) / "tools" / "stress" / "config" / name;
        }

        /// The scenes the app ships
        static Path ShippedSceneConfig() {
            return ShippedConfig("SceneConfig.xml");
        }

        void StartGame(const Vector<String>& arguments = {}) {
            CoreManager::GetCommandLine().Set(arguments);
            _renderer = New<BECore::Tests::RecordingRenderer>();
            CoreManager::GetRendererManager().SetRenderer(_renderer);

            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromFile(ShippedSceneConfig())) << ShippedSceneConfig().CStr();
            _manager = BECore::Tests::LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            BECore::Tests::EngineEnvironment::UseSceneManager(_manager);

            AppManager::GetInstance().Initialize();
            ASSERT_NE(StressGame::GetActive(), nullptr);
        }

        void TearDown() override {
            AppManager::GetInstance().Shutdown();
            BECore::Tests::EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetCommandLine().Set({});
            CoreManager::GetTime().Reset();
        }

        void SetCount(uint32_t count) {
            StressGame::GetActive()->GetState().SetCount(count);
        }

        /// Puts a StressStateComponent of @p count on a new node of the scene @p sceneName, as a game that is not BagiStress does in its scene file
        IntrusivePtr<StressStateComponent> AddStateComponent(const char* sceneName, uint32_t count) {
            IntrusivePtr<StressStateComponent> component = New<StressStateComponent>();
            component->_count = count;
            GetScene(sceneName).GetRootNode().AddChild("State"_intern)->AddComponent(component);
            return component;
        }

        /// One frame of the scene: the clock, the update (the tweens are advanced by the test when it wants them)
        void Update() {
            CoreManager::GetTime().Advance(kFrame);
            _manager->UpdateAll();
        }

        void Draw() {
            _renderer->ClearCalls();
            _manager->DrawAll();
        }

        Scene& GetScene(const char* name) const {
            return *_manager->GetSceneByName(PoolString::Intern(name));
        }

        /// The child of the root of @p scene named @p name; a failure and the root when there is none
        static SceneNode& Node(Scene& scene, PoolString name) {
            for (const auto& node : scene.GetRootNode().GetChildren()) {
                if (node->GetName() == name) {
                    return *node;
                }
            }
            ADD_FAILURE() << "no node " << name.CStr() << " in " << scene.GetName().CStr();
            return scene.GetRootNode();
        }

        SceneNode& Node(const char* sceneName, PoolString name) const {
            return Node(GetScene(sceneName), name);
        }

        /// The node `Field` of the scene @p sceneName
        SceneNode& Field(const char* sceneName) const {
            return Node(sceneName, "Field"_intern);
        }

        IntrusivePtr<BECore::Tests::RecordingRenderer> _renderer;
        IntrusivePtr<SceneManager> _manager;
    };

}  // namespace BECore::Stress::Tests
