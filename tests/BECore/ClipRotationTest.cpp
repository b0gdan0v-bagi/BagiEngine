// The `Rotation` track kind: three angles of a key, interpolated and blended one by one, written as a turn.

#include <BECore/Animation/Easing.h>
#include <BECore/Animation/TweenManager.h>
#include <BECore/ClipMixFixture.h>
#include <BECore/Clips/ClipPlayer.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Math/QuatDegrees.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Components/AnimationPlayerComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Common/AllocCheck.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/SceneTestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace ClipTest;

    namespace {

        constexpr StringView kTurnPath = "component/TransformComponent/rotation";
        constexpr float kTolerance = 1e-5f;

        ClipKey TurnKey(float time, const Vec3& degrees, EaseType ease = EaseType::Linear) {
            ClipKey key = Key(time, degrees.x, ease);
            key.valueY = degrees.y;
            key.valueZ = degrees.z;
            return key;
        }

        /// A turn from @p from to @p to in one second
        AnimationClip Turn(const Vec3& from, const Vec3& to, EaseType ease = EaseType::Linear) {
            return ClipOf({Track(kTurnPath, ClipTrackKind::Rotation, {TurnKey(0.0f, from, ease), TurnKey(1.0f, to)})});
        }

        void ExpectTurn(const Quat& turn, const Vec3& degrees) {
            const Quat expected = QuatFromEulerDegrees(degrees);
            EXPECT_NEAR(turn.x, expected.x, kTolerance);
            EXPECT_NEAR(turn.y, expected.y, kTolerance);
            EXPECT_NEAR(turn.z, expected.z, kTolerance);
            EXPECT_NEAR(turn.w, expected.w, kTolerance);
        }

        class ClipRotationTest : public ClipMixFixture {
        protected:
            void SetUp() override {
                ASSERT_NO_FATAL_FAILURE(ClipMixFixture::SetUp());
                if (!_node->GetComponent<TransformComponent>()) {
                    _node->AddComponent(New<TransformComponent>());
                }
            }

            const Quat& Rotation() const {
                return Require(_node->GetComponent<TransformComponent>()).GetRotation();
            }
        };

    }  // namespace

    TEST_F(ClipRotationTest, EachAngleIsInterpolatedOnItsOwnSoAFullTurnGoesRound) {
        const auto handle = PlayClip(_tweens, *_node, Turn({0.0f, 0.0f, 30.0f}, {0.0f, 360.0f, 30.0f}));

        ASSERT_TRUE(handle->Seek(0.0f));
        ExpectTurn(Rotation(), {0.0f, 0.0f, 30.0f});
        ASSERT_TRUE(handle->Seek(0.5f));
        ExpectTurn(Rotation(), {0.0f, 180.0f, 30.0f});
        Frames(4);
        ExpectTurn(Rotation(), {0.0f, 360.0f, 30.0f});
    }

    TEST_F(ClipRotationTest, TheEaseOfAKeyShapesTheAngles) {
        const auto handle = PlayClip(_tweens, *_node, Turn({0.0f, 0.0f, 0.0f}, {80.0f, 0.0f, 0.0f}, EaseType::QuadIn));

        ASSERT_TRUE(handle->Seek(0.5f));

        ExpectTurn(Rotation(), {20.0f, 0.0f, 0.0f});
    }

    TEST_F(ClipRotationTest, MixedLayersTakeTheWeightedMeanOfEachAngle) {
        const IntrusivePtr<ClipLayer> still = Start(Turn({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}), 0.75f);
        const IntrusivePtr<ClipLayer> turned = Start(Turn({40.0f, 360.0f, 80.0f}, {40.0f, 360.0f, 80.0f}), 0.25f);
        Frames(1);

        ExpectTurn(Rotation(), {10.0f, 90.0f, 20.0f});

        _mixer->Remove(Require(still));
        ExpectTurn(Rotation(), {40.0f, 360.0f, 80.0f});
    }

    TEST_F(ClipRotationTest, AWriteOfAPlainOrAMixedTurnAllocatesNothing) {
        const auto handle = PlayClip(_tweens, *_node, Turn({0.0f, 0.0f, 0.0f}, {0.0f, 90.0f, 0.0f}));
        const IntrusivePtr<ClipLayer> first = Start(Turn({0.0f, 0.0f, 0.0f}, {90.0f, 0.0f, 0.0f}), 0.5f);
        const IntrusivePtr<ClipLayer> second = Start(Turn({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 90.0f}), 0.5f);
        Frames(1);

        ExpectNoAllocations([&] { Frames(2); });
    }

    TEST_F(ClipRotationTest, OnlyATurnTakesARotationTrackAndATurnTakesNoOther) {
        const AnimationClip clip =
            ClipOf({Track("component/TransformComponent/x", ClipTrackKind::Rotation, {TurnKey(0.0f, {1.0f, 2.0f, 3.0f})}), Track(kTurnPath, ClipTrackKind::Float, {Key(0.0f, 1.0f)}),
                    Track(kTurnPath, ClipTrackKind::Vec2, {OffsetKey(0.0f, 1.0f, 2.0f)}), Track(kTurnPath, ClipTrackKind::Rotation, {TurnKey(0.0f, {1.0f, 2.0f, 3.0f})})});

        const Vector<ClipTrackFault> faults = CheckClip(*_node, clip);

        ASSERT_EQ(faults.size(), 3U);
        for (size_t index = 0; index < faults.size(); ++index) {
            EXPECT_EQ(faults[index].track, index);
            EXPECT_NE(faults[index].reason.find("not of the type"), String::npos) << faults[index].reason.c_str();
        }
    }

    TEST(ClipRotationSceneTest, AClipLoadedWithASceneTurnsTheSunOfTheFilledScene) {
        EngineEnvironment::EnsureCoreServices();
        const IntrusivePtr<RecordingRenderer> renderer = New<RecordingRenderer>();
        CoreManager::GetRendererManager().SetRenderer(renderer);
        renderer->SetGpuDevice(New<RecordingGpuDevice>());
        XmlDeserializer reader;
        ASSERT_TRUE(reader.LoadFromString(R"(
<SceneManager><scenes><scene type="Scene" name="Space"><nodes>
  <node name="Day"><components><component type="AnimationPlayerComponent"><clip><tracks>
    <track path="child/Sun/component/TransformComponent/rotation" kind="Rotation"><keys>
      <key time="0" value="-60" valueY="0" valueZ="0"/><key time="1" value="-10" valueY="90" valueZ="0"/></keys></track>
  </tracks></clip></component></components>
  <children>
    <node name="Camera"><components><component type="Camera3DComponent"/></components></node>
    <node name="Sun"><components><component type="TransformComponent"/><component type="DirectionalLightComponent"/></components></node>
    <node name="Box"><components><component type="MeshRendererComponent"/></components></node>
  </children></node>
</nodes></scene></scenes></SceneManager>)"));
        IntrusivePtr<SceneManager> manager = New<SceneManager>();
        manager->Deserialize(reader);
        ASSERT_FALSE(reader.HasErrors());
        manager->Initialize();
        Scene& scene = Require(manager->GetSceneByName("Space"_intern));
        SceneSpatialSystem* const system = scene.FindSystem<SceneSpatialSystem>();
        ASSERT_NE(system, nullptr);
        AnimationPlayerComponent& player = Require(Require(FindNodeBelow(scene.GetRootNode(), "Day")).GetComponent<AnimationPlayerComponent>());
        const TransformComponent& sun = Require(Require(FindNodeBelow(scene.GetRootNode(), "Sun")).GetComponent<TransformComponent>());

        ASSERT_TRUE(player.Seek(0.0f));
        ASSERT_TRUE(system->Fill(*renderer));
        const Vec3 high = system->GetFilledScene().light.direction;
        ASSERT_TRUE(player.Seek(1.0f));
        ASSERT_TRUE(system->Fill(*renderer));
        const Vec3 low = system->GetFilledScene().light.direction;

        ExpectTurn(sun.GetRotation(), {-10.0f, 90.0f, 0.0f});
        // The light goes down less steeply and has come round about Y
        EXPECT_LT(high.y, low.y);
        EXPECT_LT(low.y, 0.0f);
        EXPECT_NEAR(high.x, 0.0f, kTolerance);
        EXPECT_GT(std::abs(low.x), 0.9f);

        manager.Reset();
        CoreManager::GetRendererManager().SetRenderer({});
    }

}  // namespace BECore::Tests
