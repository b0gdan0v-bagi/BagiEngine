// The example of the physics page of the guide (docs/guide/examples/physics/): a mesh terrain, a crystal with a hull collider on a node that showed a model, and a
// ball over a ramp. The page says where each comes to rest; these cases hold it. The models are the demo's own (assets/models), which the fixture mounts.

#include <BECore/Logger/LogEvent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <Common/LogRecorder.h>
#include <Common/Require.h>
#include <Physics/PhysicsSimulation.h>
#include <tests/DemoSceneFixture.h>

namespace BECore::Demo::Tests {

    namespace {

        constexpr int kStepsOfTwoSeconds = 2 * 60;
        constexpr int kStepsOfFiveSeconds = 5 * 60;
        // The crystal is 1 m tall about its origin and the terrain's plain is at 0, so what lies on it has its centre between a quarter and a metre up
        constexpr float kLowestRest = 0.2f;
        constexpr float kHighestRest = 1.0f;

        /// The page reads the example from the source tree, as the picture of a page does
        Path ExampleScene() {
            return Path(BagiContentRoots::kEngine) / "docs" / "guide" / "examples" / "physics" / "config" / "SceneConfig.xml";
        }

    }  // namespace

    class DemoGuidePhysicsTest : public DemoSceneFixture {
    protected:
        void SetUp() override {
            ASSERT_NO_FATAL_FAILURE(LoadScene(ExampleScene()));
            GiveDevice();
            _log.emplace();
        }

        void TearDown() override {
            _log.reset();
            DemoSceneFixture::TearDown();
        }

        void Steps(int count) {
            Time& time = CoreManager::GetTime();
            for (int i = 0; i < count; ++i) {
                time.Advance(time.GetFixedDeltaTime());
                _manager->UpdateAll();
            }
        }

        Vec3 PositionOf(const char* name) const {
            return BECore::Tests::Require(Node(name).GetComponent<TransformComponent>()).GetPosition();
        }

        Optional<BECore::Tests::LogRecorder> _log;
    };

    TEST_F(DemoGuidePhysicsTest, TheCrystalAndTheBallFallOnTheTerrainAndTheLogIsClean) {
        const Vec3 crystal = PositionOf("Crystal");

        Steps(kStepsOfFiveSeconds);

        const PhysicsSimulationReport report = PhysicsSimulation::GetInstance().MakeReport();
        EXPECT_TRUE(report.built);
        EXPECT_EQ(report.bodies, 3) << "the terrain, the crystal and the ball";
        EXPECT_LT(PositionOf("Crystal").y, crystal.y);
        EXPECT_GT(PositionOf("Crystal").y, kLowestRest) << "the hull went through the terrain";
        EXPECT_LT(PositionOf("Crystal").y, kHighestRest);
        LogEvent::Flush();
        for (const LogLevel level : {LogLevel::Warning, LogLevel::Error}) {
            const Vector<String> messages = BECore::Tests::Require(_log).Messages(level, {});
            EXPECT_TRUE(messages.empty()) << messages.front().c_str();
        }
    }

    TEST_F(DemoGuidePhysicsTest, TheBallRollsDownTheRampTowardPlusZAndOffTheNearEdgeWhichHasNoWall) {
        const Vec3 start = PositionOf("Ball");

        Steps(kStepsOfTwoSeconds);
        EXPECT_GT(PositionOf("Ball").z, start.z + 1.5f);
        EXPECT_GT(PositionOf("Ball").y, 0.0f);

        Steps(kStepsOfFiveSeconds);
        EXPECT_LT(PositionOf("Ball").y, 0.0f) << "the example has no wall: the ball leaves the terrain and falls";
    }

}  // namespace BECore::Demo::Tests
