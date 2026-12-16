#include <BECore/GameManager/CoreManager.h>
#include <BECore/Math/Quat.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Time/Time.h>
#include <Common/EngineEnvironment.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Demo/Components/DemoOrbitComponent.h>
#include <Demo/Components/DemoSpinComponent.h>
#include <cmath>
#include <gtest/gtest.h>
#include <numbers>

namespace BECore::Demo::Tests {

    namespace {

        // A power of two, so the sums of frame times are exact
        constexpr double kFrame = 1.0 / 32.0;
        constexpr int kFramesPerSecond = 32;
        constexpr float kTolerance = 1e-4f;
        constexpr float kQuarterTurnRadians = std::numbers::pi_v<float> / 2.0f;
        constexpr Vec3 kForward{0.0f, 0.0f, -1.0f};

        constexpr StringView kNodes = R"(
<node name="Orbiter"><components>
  <component type="TransformComponent"/>
  <component type="DemoOrbitComponent" radius="8" height="4" degreesPerSecond="90" startDegrees="0"><target x="1" y="2" z="-3"/></component>
</components></node>
<node name="Backwards"><components>
  <component type="TransformComponent"/>
  <component type="DemoOrbitComponent" radius="8" height="4" degreesPerSecond="-90" startDegrees="0"><target x="1" y="2" z="-3"/></component>
</components></node>
<node name="Spinner"><components>
  <component type="TransformComponent" y="5"><rotation x="0.38268343" y="0" z="0" w="0.92387953"/></component>
  <component type="DemoSpinComponent" degreesPerSecond="90"/>
</components></node>
<node name="Bare"><components><component type="DemoOrbitComponent"/><component type="DemoSpinComponent"/></components></node>)";

    }  // namespace

    class DemoOrbitTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            BECore::Tests::EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetTime().Reset();
            Start();
        }

        void TearDown() override {
            BECore::Tests::EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            CoreManager::GetTime().Reset();
        }

        /// A new scene from the same text and a clock at zero: a second start of the same run
        void Start() {
            CoreManager::GetTime().Reset();
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(BECore::Tests::SceneConfigText(kNodes).c_str()));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            BECore::Tests::EngineEnvironment::UseSceneManager(_manager);
        }

        void Run(int frames) {
            for (int i = 0; i < frames; ++i) {
                CoreManager::GetTime().Advance(kFrame);
                _manager->UpdateAll();
            }
        }

        SceneNode& Node(StringView name) const {
            return BECore::Tests::Require(BECore::Tests::FindNodeBelow(BECore::Tests::Require(_manager->GetActiveScene()).GetRootNode(), name));
        }

        TransformComponent& Transform(StringView name) const {
            return BECore::Tests::Require(Node(name).GetComponent<TransformComponent>());
        }

        IntrusivePtr<SceneManager> _manager;
    };

    namespace {

        void ExpectSameRotation(const Quat& actual, const Quat& expected) {
            for (const Vec3& axis : {Vec3{1.0f, 0.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f}}) {
                const Vec3 a = actual.Rotate(axis);
                const Vec3 e = expected.Rotate(axis);
                EXPECT_NEAR(a.x, e.x, kTolerance);
                EXPECT_NEAR(a.y, e.y, kTolerance);
                EXPECT_NEAR(a.z, e.z, kTolerance);
            }
        }

    }  // namespace

    TEST_F(DemoOrbitTest, TheNodeKeepsItsRadiusAndHeightAndLooksAtTheTarget) {
        const Vec3 target{1.0f, 2.0f, -3.0f};
        int done = 0;
        for (const int frames : {1, 9, 40, 200}) {
            Run(frames - done);
            done = frames;
            const Vec3 at = Transform("Orbiter").GetPosition();
            EXPECT_NEAR(std::hypot(at.x - target.x, at.z - target.z), 8.0f, kTolerance) << frames;
            EXPECT_NEAR(at.y - target.y, 4.0f, kTolerance) << frames;
            const Vec3 look = Transform("Orbiter").GetRotation().Rotate(kForward);
            const Vec3 toTarget = (target - at).Normalized();
            EXPECT_NEAR(Dot(look, toTarget), 1.0f, kTolerance) << frames;
        }
    }

    TEST_F(DemoOrbitTest, TheAngleFollowsGameTimeFromTheFirstUpdate) {
        Run(1);
        const Vec3 start = Transform("Orbiter").GetPosition();
        EXPECT_NEAR(start.x, 1.0f, kTolerance) << "angle 0 stands on +Z of the target";
        EXPECT_NEAR(start.z, -3.0f + 8.0f, kTolerance);

        Run(kFramesPerSecond);  // a second of game time at 90 degrees a second
        const Vec3 quarter = Transform("Orbiter").GetPosition();
        EXPECT_NEAR(quarter.x, 1.0f + 8.0f, kTolerance);
        EXPECT_NEAR(quarter.z, -3.0f, kTolerance);
        ExpectSameRotation(Transform("Orbiter").GetRotation(), Quat::FromAxisAngle({0.0f, 1.0f, 0.0f}, kQuarterTurnRadians) * Quat::FromAxisAngle({1.0f, 0.0f, 0.0f}, -std::atan2(4.0f, 8.0f)));
    }

    TEST_F(DemoOrbitTest, ANegativeSpeedTurnsTheOtherWay) {
        Run(1 + kFramesPerSecond);
        EXPECT_NEAR(Transform("Backwards").GetPosition().x, 1.0f - 8.0f, kTolerance);
        EXPECT_NEAR(Transform("Orbiter").GetPosition().x, 1.0f + 8.0f, kTolerance);
    }

    TEST_F(DemoOrbitTest, TheSameFramesFromASecondStartGiveTheSamePose) {
        constexpr int kFrames = 37;
        Run(kFrames);
        const Vec3 first = Transform("Orbiter").GetPosition();
        const Quat firstTurn = Transform("Orbiter").GetRotation();

        ASSERT_NO_FATAL_FAILURE(Start());
        Run(kFrames);
        EXPECT_EQ(Transform("Orbiter").GetPosition(), first);
        EXPECT_EQ(Transform("Orbiter").GetRotation(), firstTurn);
    }

    TEST_F(DemoOrbitTest, TheSpinTurnsAboutUpFromTheRotationItHadAtTheFirstUpdate) {
        const Quat base = Transform("Spinner").GetRotation();
        Run(1);
        ExpectSameRotation(Transform("Spinner").GetRotation(), base);

        Run(kFramesPerSecond);
        ExpectSameRotation(Transform("Spinner").GetRotation(), base * Quat::FromAxisAngle({0.0f, 1.0f, 0.0f}, kQuarterTurnRadians));
        EXPECT_EQ(Transform("Spinner").GetPosition().y, 5.0f) << "a spin writes no position";
    }

    TEST_F(DemoOrbitTest, ANodeWithNoTransformIsLeftAlone) {
        Run(kFramesPerSecond);
        EXPECT_FALSE(Node("Bare").GetComponent<TransformComponent>());
    }

}  // namespace BECore::Demo::Tests
