// A steady frame of a physics scene: no allocation of the engine, no new block of Box2D

#include <BECore/Physics/PhysicsSceneTestSupport.h>
#include <Common/AllocCheck.h>
#include <Physics/Box2dRuntime.h>
#include <Physics/Components/RigidBodyComponent.h>

namespace BECore::Tests {

    namespace {

        constexpr int kSteadySteps = kStepsPerSecond;

        class PhysicsAllocationTest : public PhysicsSceneTest {
        protected:
            /// A scene whose steady step holds every kind of work: bodies awake and asleep, a kinematic body, a body under a parent, a teleport
            void LoadSteadyScene() {
                constexpr StringView kTurner = R"(<node name="Turner"><components><component type="TransformComponent" x="560" y="300"/><component type="RectComponent" width="120" height="16"/>
                    <component type="RigidBodyComponent" bodyType="Kinematic"><angularVelocity x="0" y="0" z="1"/></component><component type="BoxColliderComponent"/></components></node>)";
                const String group =
                    Format(R"(<node name="Group"><components><component type="TransformComponent" x="100" y="0"/></components><children>{}</children></node>)", BallNode("Child", 40.0f, 340.0f));
                ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}{}{}", kWorld, kFloor, BallNode("Awake", 200.0f, 360.0f, R"(sleepAllowed="false")"), BallNode("Asleep", 380.0f, 360.0f), kTurner, group,
                                                    BallNode("Dragged", 500.0f, 100.0f))));
            }

            /// What a drag from outside does in one step: the node of a body is put elsewhere
            void Drag(int step) {
                Component<TransformComponent>("Dragged").SetPosition2D({500.0f + static_cast<float>(step % 2) * 10.0f, 100.0f});
            }
        };

    }  // namespace

    TEST_F(PhysicsAllocationTest, ASteadyFrameAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(LoadSteadyScene());
        for (int step = 0; step < kSettleSteps; ++step) {
            Drag(step);
            Step();
        }
        ASSERT_FALSE(Component<RigidBodyComponent>("Asleep").IsAwake());
        ASSERT_TRUE(Component<RigidBodyComponent>("Awake").IsAwake());
        const Box2dMemoryStats before = Box2dRuntime::GetMemoryStats();

        ExpectNoAllocations([&] {
            for (int step = 0; step < kSteadySteps; ++step) {
                Drag(step);
                Step();
            }
        });

        EXPECT_EQ(Box2dRuntime::GetMemoryStats().allocatedBlocks, before.allocatedBlocks);
    }

}  // namespace BECore::Tests
