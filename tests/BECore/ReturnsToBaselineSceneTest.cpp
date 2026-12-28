// What a scene switch, a streamed piece and a particle emitter make while they are there is gone when they are not.

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/ParticleEmitter3DComponent.h>
#include <BECore/Time/Time.h>
#include <BECore/WorldStreamingFixture.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/ReturnsToBaseline.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr double kFrame = 1.0 / 32.0;
        constexpr int kFramesToRun = 4;
        constexpr int kFramesToOutliveAParticle = 16;
        constexpr uint32_t kSpriteSide = 8;

        constexpr const char* kMenuScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Menu"><nodes>
    <node name="Title"><components>
      <component type="TransformComponent" x="10" y="20"/>
      <component type="RectComponent" width="0" height="0"/>
      <component type="TextComponent" text="Menu" fontSize="24"/>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        // Added and removed around each switch: the sprite gets its texture from the test, the emitter runs while the scene is the active one
        constexpr const char* kLevelScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Level"><nodes>
    <node name="Hero"><components>
      <component type="TransformComponent" x="10" y="20"/>
      <component type="RectComponent" width="8" height="8"/>
      <component type="SpriteRendererComponent"/>
    </components></node>
    <node name="Score"><components>
      <component type="TransformComponent" x="10" y="60"/>
      <component type="RectComponent" width="0" height="0"/>
      <component type="TextComponent" text="Score 120" fontSize="32"/>
    </components></node>
    <node name="Sparks"><components>
      <component type="TransformComponent"/>
      <component type="RectComponent" width="0" height="0"/>
      <component type="ParticleEmitterComponent"><effect looping="true" rate="32" lifetimeMin="0.25" lifetimeMax="0.25"/></component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        class ReturnsToBaselineSceneSwitchTest : public UISceneFixture {
        protected:
            void SetUp() override {
                UISceneFixture::SetUp();
                CoreManager::GetTime().Reset();
                ASSERT_NO_FATAL_FAILURE(LoadScene(kMenuScenesXml));
                _manager->SetActiveScene("Menu"_intern);
            }

            void TearDown() override {
                UISceneFixture::TearDown();
                CoreManager::GetTime().Reset();
            }

            void Frame() {
                CoreManager::GetTime().Advance(kFrame);
                _manager->UpdateAll();
                _renderer->ClearCalls();
                _manager->DrawAll();
            }

            void Enter() {
                XmlDeserializer reader;
                ASSERT_TRUE(reader.LoadFromString(kLevelScenesXml));
                const IntrusivePtr<SceneManager> loaded = LoadTestScenes(reader);
                ASSERT_FALSE(reader.HasErrors());
                const IntrusivePtr<Scene> level = At(loaded->GetScenes(), 0);
                ASSERT_TRUE(loaded->RemoveScene(*level));
                ASSERT_TRUE(_manager->AddScene(level));
                SceneNode& hero = Require(FindNodeBelow(level->GetRootNode(), "Hero"));
                Require(hero.GetComponent<SpriteRendererComponent>()).SetTexture(MakeTexture(*_renderer, kSpriteSide, kSpriteSide));
                _manager->SetActiveScene("Level"_intern);
                Frame();
            }

            void Leave() {
                _manager->SetActiveScene("Menu"_intern);
                ASSERT_TRUE(_manager->RemoveScene(Require(_manager->GetSceneByName("Level"_intern))));
            }
        };

        class ReturnsToBaselineStreamingTest : public WorldStreamingFixture {
        protected:
            void SetUp() override {
#if BE_SINGLE_THREAD
                GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
                WorldStreamingFixture::SetUp();
                CoreManager::GetResourceManager().ClearCache();
                _renderer->SetGpuDevice(_device);
                CoreManager::GetRendererManager().SetRenderer(_renderer);
                WriteBytes(_dir / "cell.glb", MakeTetrahedronGlb());
                WriteBytes(_dir / "cell.wav", MakeSilence(1000));
                WritePiece("world_assets", Format(R"(<component type="TransformComponent"/><component type="ModelRendererComponent" model="{}"/><component type="AudioSourceComponent" clip="{}"/>)",
                                                  VirtualPath("cell.glb"), VirtualPath("cell.wav")));
            }

            void TearDown() override {
                if (IsSkipped()) {
                    return;
                }
                WorldStreamingFixture::TearDown();
                CoreManager::GetRendererManager().SetRenderer({});
                CoreManager::GetResourceManager().ClearCache();
            }

            void MoveAndSettle(float x) {
                MoveFocus(x);
                Settle();
            }

            IntrusivePtr<RecordingRenderer> _renderer = New<RecordingRenderer>();
            IntrusivePtr<RecordingGpuDevice> _device = New<RecordingGpuDevice>();
        };

        // One emitter of each dimension, both silent until played
        constexpr const char* kEmitterScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Flat"><components>
      <component type="TransformComponent"/>
      <component type="RectComponent" width="0" height="0"/>
      <component type="ParticleEmitterComponent" playOnStart="false"><effect looping="true" rate="32" lifetimeMin="0.25" lifetimeMax="0.25"/></component>
    </components></node>
    <node name="Deep"><components>
      <component type="TransformComponent"/>
      <component type="ParticleEmitter3DComponent" playOnStart="false"><effect looping="true" rate="32" lifetimeMin="0.25" lifetimeMax="0.25"/></component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        class ReturnsToBaselineEmitterTest : public UISceneFixture {
        protected:
            void SetUp() override {
                UISceneFixture::SetUp();
                CoreManager::GetTime().Reset();
                _renderer->SetGpuDevice(_device);
                ASSERT_NO_FATAL_FAILURE(LoadScene(kEmitterScenesXml));
                _manager->SetActiveScene("Main"_intern);
            }

            void TearDown() override {
                UISceneFixture::TearDown();
                CoreManager::GetTime().Reset();
            }

            void Frames(int count) {
                for (int i = 0; i < count; ++i) {
                    CoreManager::GetTime().Advance(kFrame);
                    _manager->UpdateAll();
                    _renderer->ClearCalls();
                    _manager->DrawAll();
                }
            }

            template <typename T>
            T& Emitter(StringView node) {
                Scene& scene = Require(_manager->GetSceneByName("Main"_intern));
                return Require(Require(FindNodeBelow(scene.GetRootNode(), node)).GetComponent<T>());
            }

            /// @p stop ends what Play() started
            template <typename TStop>
            ::testing::AssertionResult Returns(ParticleEmitterBaseComponent& emitter, TStop stop) {
                const auto run = [this, &emitter] {
                    emitter._effect.looping = true;
                    emitter.Play();
                    Frames(kFramesToRun);
                };
                const auto end = [this, &emitter, stop] {
                    stop(emitter);
                    Frames(kFramesToOutliveAParticle);
                };
                return ReturnsToBaseline({*_renderer, _device.Get(), [this] { Frames(1); }}, [] {}, run, end);
            }

            IntrusivePtr<RecordingGpuDevice> _device = New<RecordingGpuDevice>();
        };

    }  // namespace

    TEST_F(ReturnsToBaselineSceneSwitchTest, ASceneWithSpritesTextAndSparksLeavesNothingAfterTheSwitchBack) {
        EXPECT_TRUE(ReturnsToBaseline(
            {*_renderer, nullptr, [this] { Frame(); }},
            [this] {
                // The atlases of the level's texts are kept for good
                Enter();
                Leave();
            },
            [this] { Enter(); }, [this] { Leave(); }));
    }

    TEST_F(ReturnsToBaselineStreamingTest, APieceTakenOutGivesBackItsAssets) {
        LoadWorld(static_cast<float>(kApart));
        Add(0.0, "nodes/world_assets");
        Settle();
        EXPECT_TRUE(ReturnsToBaseline(
            {*_renderer, _device.Get(), [this] { Frame(); }}, [] {},
            [this] {
                MoveAndSettle(0.0f);
                EXPECT_EQ(Pieces(), "Cell 0");
            },
            [this] {
                MoveAndSettle(static_cast<float>(kApart));
                EXPECT_EQ(Pieces(), "");
            }));
    }

    TEST_F(ReturnsToBaselineEmitterTest, AStoppedFlatEmitterStopsAskingForFrames) {
        EXPECT_TRUE(Returns(Emitter<ParticleEmitterComponent>("Flat"), [](ParticleEmitterBaseComponent& emitter) { emitter.Stop(); }));
    }

    TEST_F(ReturnsToBaselineEmitterTest, AStoppedSpatialEmitterStopsAskingForFrames) {
        EXPECT_TRUE(Returns(Emitter<ParticleEmitter3DComponent>("Deep"), [](ParticleEmitterBaseComponent& emitter) { emitter.Stop(); }));
    }

    TEST_F(ReturnsToBaselineEmitterTest, LoopingSwitchedOffStopsTheFlatEmitterAskingForFrames) {
        EXPECT_TRUE(Returns(Emitter<ParticleEmitterComponent>("Flat"), [](ParticleEmitterBaseComponent& emitter) { emitter._effect.looping = false; }));
    }

    TEST_F(ReturnsToBaselineEmitterTest, LoopingSwitchedOffStopsTheSpatialEmitterAskingForFrames) {
        EXPECT_TRUE(Returns(Emitter<ParticleEmitter3DComponent>("Deep"), [](ParticleEmitterBaseComponent& emitter) { emitter._effect.looping = false; }));
    }

}  // namespace BECore::Tests
