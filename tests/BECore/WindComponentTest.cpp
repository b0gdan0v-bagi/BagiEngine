#include <BECore/ContentValidateFixture.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Scene/Spatial/WindClock.h>
#include <BECore/Scene/Spatial/WindComponent.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <Common/AllocCheck.h>
#include <Common/AsksForAFrame.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <gtest/gtest.h>
#include <limits>
#include <numbers>

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 1e-5f;
        constexpr double kStep = 1.0 / 32.0;

        constexpr StringView kScene = R"(
<SceneManager><scenes><scene type="Scene" name="Space"><nodes>
  <node name="Eye"><components><component type="Camera3DComponent"/></components></node>
  <node name="Box"><components><component type="MeshRendererComponent"/></components></node>
  <node name="First"><components>
    <component type="WindComponent" yawDegrees="90" strength="2" gusts="0.25" gustSize="6" gustSpeed="3" swayFrequency="1.5"/>
  </components></node>
  <node name="Second"><components><component type="WindComponent" strength="0.5"/></components></node>
</nodes></scene></scenes></SceneManager>)";

        class WindComponentTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _renderer = New<RecordingRenderer>();
                CoreManager::GetRendererManager().SetRenderer(_renderer);
                _renderer->SetGpuDevice(New<RecordingGpuDevice>());
                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(String(kScene)));
                _manager = LoadTestScenes(deserializer);
                ASSERT_FALSE(deserializer.HasErrors());
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Space"_intern);
                ASSERT_NE(_scene, nullptr);
                _system = _scene->FindSystem<SceneSpatialSystem>();
                ASSERT_NE(_system, nullptr);
                _first = Node("First").GetComponent<WindComponent>();
                _second = Node("Second").GetComponent<WindComponent>();
                ASSERT_NE(_first, nullptr);
                ASSERT_NE(_second, nullptr);
            }

            void TearDown() override {
                _manager.Reset();
                CoreManager::GetRendererManager().SetRenderer({});
                CoreManager::GetPlaySession().Reset();
                CoreManager::GetTime().Reset();
                CoreManager::GetFrameDemand().Reset();
            }

            SceneNode& Node(StringView name) const {
                return Require(FindNodeBelow(_scene->GetRootNode(), name));
            }

            const Wind3D& Fill() {
                EXPECT_TRUE(_system->Fill(*_renderer));
                return _system->GetFilledScene().wind;
            }

            IntrusivePtr<RecordingRenderer> _renderer;
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            SceneSpatialSystem* _system = nullptr;
            IntrusivePtr<WindComponent> _first;
            IntrusivePtr<WindComponent> _second;
        };

        class WindContentTest : public ContentValidateFixture {};

    }  // namespace

    TEST_F(WindComponentTest, TheFieldsOfTheFirstShownWindAndTheTimeOfTheAppReachTheScene) {
        CoreManager::GetTime().Advance(kStep);

        const Wind3D& wind = Fill();

        EXPECT_NEAR(wind.yawRadians, std::numbers::pi_v<float> / 2.0f, kTolerance) << "the field is in degrees";
        EXPECT_EQ(wind.strength, 2.0f);
        EXPECT_EQ(wind.gusts, 0.25f);
        EXPECT_EQ(wind.gustSize, 6.0f);
        EXPECT_EQ(wind.gustSpeed, 3.0f);
        EXPECT_EQ(wind.swayFrequency, 1.5f);
        EXPECT_EQ(wind.time, CoreManager::GetTime().GetTotalTime());

        CoreManager::GetTime().Advance(kStep);
        EXPECT_EQ(Fill().time, CoreManager::GetTime().GetTotalTime());
    }

    TEST_F(WindComponentTest, WithTheFirstDisabledHiddenOrRemovedTheNextOneCountsAndWithNoneThereIsNoWind) {
        _first->SetEnabled(false);
        EXPECT_EQ(Fill().strength, 0.5f);

        _first->SetEnabled(true);
        Node("First").SetVisible(false);
        EXPECT_EQ(Fill().strength, 0.5f);

        Node("First").SetVisible(true);
        EXPECT_EQ(Fill().strength, 2.0f);
        Node("First").RemoveComponent("WindComponent"_intern);
        EXPECT_EQ(Fill().strength, 0.5f);

        _second->SetEnabled(false);
        EXPECT_EQ(Fill().strength, 0.0f);
    }

    TEST_F(WindComponentTest, WhileTheScenesAreEditedTheWindStandsThoughTheTimeOfTheAppGoesOn) {
        CoreManager::GetPlaySession().BeginEditing();
        const double standing = Fill().time;

        CoreManager::GetTime().Advance(kStep);
        EXPECT_EQ(Fill().time, standing);

        CoreManager::GetPlaySession().Reset();  // back to Play, as a game starts
        EXPECT_EQ(Fill().time, CoreManager::GetTime().GetTotalTime());
    }

    TEST_F(WindComponentTest, AHeldDecorationKeepsTheWindAtItsLastTime) {
        FrameDemand& demand = CoreManager::GetFrameDemand();
        demand.Configure({.mode = FramePacingMode::OnDemand});
        CoreManager::GetTime().Advance(kStep);
        const double held = Fill().time;

        demand.Configure({.mode = FramePacingMode::OnDemand, .lowPower = true});
        CoreManager::GetTime().Advance(kStep);
        EXPECT_EQ(Fill().time, held);

        demand.Configure({.mode = FramePacingMode::OnDemand});
        EXPECT_EQ(Fill().time, CoreManager::GetTime().GetTotalTime());
    }

    TEST_F(WindComponentTest, AWindThatBendsNothingAsksForNoFrame) {
        FrameDemand& demand = CoreManager::GetFrameDemand();
        demand.Configure({.mode = FramePacingMode::OnDemand});
        Fill();

        EXPECT_FALSE(AsksForAFrame(demand, [&] {
            CoreManager::GetTime().Advance(kStep);
            Fill();
        }));
    }

    TEST_F(WindComponentTest, ASteadyFrameWithAWindAllocatesNothing) {
        Fill();
        SceneSpatialSystem& system = *_system;
        Time& time = CoreManager::GetTime();

        ExpectNoAllocations([&] {
            time.Advance(kStep);
            EXPECT_TRUE(system.Fill(*_renderer));
        });
    }

    TEST(WindClockTest, AWindThatBendsSomethingAsksForTheNextFrameOnlyWhileItsTimeMoves) {
        FrameDemand demand;
        demand.Configure({.mode = FramePacingMode::OnDemand});
        WindClock clock;
        clock.Advance(1.0, true, demand);

        EXPECT_TRUE(AsksForAFrame(demand, [&] { EXPECT_EQ(clock.Advance(2.0, true, demand), 2.0); }));
        EXPECT_FALSE(AsksForAFrame(demand, [&] { clock.Advance(2.0, true, demand); })) << "a pause";
        EXPECT_FALSE(AsksForAFrame(demand, [&] { clock.Advance(3.0, false, demand); })) << "nothing is bent";

        demand.Configure({.mode = FramePacingMode::OnDemand, .lowPower = true});
        EXPECT_FALSE(AsksForAFrame(demand, [&] { EXPECT_EQ(clock.Advance(4.0, true, demand), 3.0); })) << "decoration is held";
    }

    TEST_F(WindContentTest, NumbersThatAreNoWindAreErrors) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node name="Air"><components><component type="WindComponent" yawDegrees="-90" strength="0" gusts="0"/></components></node>)"));
        EXPECT_TRUE(BriefsOf(Validate()).empty()) << "no wind and a yaw below 0 are fine";

        WindComponent& wind = Require(Require(FindNodeBelow(_active->GetRootNode(), "Air")).GetComponent<WindComponent>());
        wind._yawDegrees = std::numeric_limits<float>::infinity();
        wind._strength = -1.0f;
        wind._gusts = std::numeric_limits<float>::quiet_NaN();
        wind._gustSize = 0.0f;
        wind._gustSpeed = -1.0f;
        wind._swayFrequency = -1.0f;

        EXPECT_EQ(BriefsOf(Validate()),
                  (Vector<String>{"Error Component Air|WindComponent|yawDegrees", "Error Component Air|WindComponent|strength", "Error Component Air|WindComponent|gusts",
                                  "Error Component Air|WindComponent|gustSize", "Error Component Air|WindComponent|gustSpeed", "Error Component Air|WindComponent|swayFrequency"}));
    }

}  // namespace BECore::Tests
