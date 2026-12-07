// A steady frame of a physics scene: no allocation of the engine, no new block of Box2D

#include <BECore/Physics/PhysicsSceneTestSupport.h>
#include <BECore/Renderer/RendererManager.h>
#include <Common/AllocCheck.h>
#include <Common/RecordingRenderer.h>
#include <Events/InputEvents.h>
#include <Physics/Box2dRuntime.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/PhysicsDebugDraw.h>

namespace BECore::Tests {

    namespace {

        constexpr int kSteadySteps = kStepsPerSecond;

        class ContactCounter : public SubscriptionHolder {
        public:
            ContactCounter() {
                Subscribe<PhysicsContactEvent, &ContactCounter::OnContact>(this);
            }

            int Count(PhysicsContactKind kind) const {
                return _counts[static_cast<size_t>(kind)];
            }
            void Reset() {
                _counts = {};
            }

        private:
            void OnContact(const PhysicsContactEvent& event) {
                ++_counts[static_cast<size_t>(event.kind)];
            }

            Array<int, EnumUtils<PhysicsContactKind>::Count()> _counts{};
        };

        class ActionCounter : public SubscriptionHolder {
        public:
            ActionCounter() {
                Subscribe<InputEvents::ActionEvent, &ActionCounter::OnAction>(this);
            }

            int entered = 0;
            int left = 0;
            int hit = 0;

        private:
            void OnAction(const InputEvents::ActionEvent& event) {
                entered += event.action == "Entered"_intern ? 1 : 0;
                left += event.action == "Left"_intern ? 1 : 0;
                hit += event.action == "Bounce"_intern ? 1 : 0;
            }
        };

        class PhysicsAllocationTest : public PhysicsSceneTest {
        protected:
            /// A scene whose steady step holds every kind of work: bodies awake and asleep, a kinematic body, a body under a parent, a teleport,
            /// a sensor entered and left, a ball that hits as it bounces, both reporting and sending actions
            void LoadSteadyScene() {
                constexpr StringView kTurner = R"(<node name="Turner"><components><component type="TransformComponent" x="560" y="300"/><component type="RectComponent" width="120" height="16"/>
                    <component type="RigidBodyComponent" bodyType="Kinematic"><angularVelocity x="0" y="0" z="1"/></component><component type="BoxColliderComponent"/></components></node>)";
                const String group =
                    Format(R"(<node name="Group"><components><component type="TransformComponent" x="100" y="0"/></components><children>{}</children></node>)", BallNode("Child", 40.0f, 340.0f));
                // Its left side is where the dragged ball reaches only at the farther of its two places
                constexpr StringView kZone = R"(<node name="Zone"><components><component type="TransformComponent" x="545" y="100"/><component type="RectComponent" width="40" height="40"/>
                    <component type="RigidBodyComponent" bodyType="Static"/><component type="BoxColliderComponent" sensor="true" reportContacts="true" enterAction="Entered" exitAction="Left"/></components></node>)";
                const String bouncer =
                    BallNode("Bouncer", 720.0f, 320.0f, R"(sleepAllowed="false")", R"(<component type="SphereColliderComponent" restitution="1" reportContacts="true" hitAction="Bounce"/>)");
                ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}{}{}{}{}", kWorld, kFloor, BallNode("Awake", 200.0f, 360.0f, R"(sleepAllowed="false")"), BallNode("Asleep", 380.0f, 360.0f), kTurner,
                                                    group, BallNode("Dragged", 500.0f, 100.0f, R"(gravityScale="0" sleepAllowed="false")"), kZone, bouncer)));
            }

            /// What a drag from outside does in one step: the node of a body is put elsewhere
            void Drag(int step) {
                Component<TransformComponent>("Dragged").SetPosition2D({500.0f + static_cast<float>(step % 2) * 10.0f, 100.0f});
            }
        };

    }  // namespace

    TEST_F(PhysicsAllocationTest, ASteadyFrameAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(LoadSteadyScene());
        ContactCounter contacts;
        ActionCounter actions;
        for (int step = 0; step < kSettleSteps; ++step) {
            Drag(step);
            Step();
        }
        ASSERT_FALSE(Component<RigidBodyComponent>("Asleep").IsAwake());
        ASSERT_TRUE(Component<RigidBodyComponent>("Awake").IsAwake());
        const Box2dMemoryStats before = Box2dRuntime::GetMemoryStats();
        contacts.Reset();
        actions.entered = actions.left = actions.hit = 0;

        ExpectNoAllocations([&] {
            for (int step = 0; step < kSteadySteps; ++step) {
                Drag(step);
                Step();
            }
        });

        EXPECT_EQ(Box2dRuntime::GetMemoryStats().allocatedBlocks, before.allocatedBlocks);
        for (const PhysicsContactKind kind : {PhysicsContactKind::SensorBegin, PhysicsContactKind::SensorEnd, PhysicsContactKind::BeginTouch, PhysicsContactKind::EndTouch, PhysicsContactKind::Hit}) {
            EXPECT_GT(contacts.Count(kind), 0) << EnumUtils<PhysicsContactKind>::ToString(kind).data();
        }
        EXPECT_GT(actions.entered, 0);
        EXPECT_GT(actions.left, 0);
        EXPECT_GT(actions.hit, 0);
    }

    TEST_F(PhysicsAllocationTest, ASteadyFrameWithTheDebugDrawAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(LoadSteadyScene());
        IntrusivePtr<RecordingRenderer> renderer = New<RecordingRenderer>();
        CoreManager::GetRendererManager().SetRenderer(renderer);
        PhysicsDebugDrawOptions& options = PhysicsDebugDraw::GetInstance().GetOptions();
        const PhysicsDebugDrawOptions before = options;
        options = {};
        options.enabled = true;
        options.bounds = true;  // the one layer that is off by default
        Step();
        b2DistanceJointDef joint = b2DefaultDistanceJointDef();
        joint.base.bodyIdA = Physics().GetState().bodies.Get(Component<RigidBodyComponent>("Floor")).body;
        joint.base.bodyIdB = Physics().GetState().bodies.Get(Component<RigidBodyComponent>("Awake")).body;
        joint.base.collideConnected = true;
        joint.enableSpring = true;
        joint.hertz = 0.0f;
        b2CreateDistanceJoint(World(), &joint);
        const auto frame = [this, &renderer](int step) {
            Drag(step);
            Step();
            renderer->ClearCalls();
            Main().Draw();
        };
        for (int step = 0; step < kSettleSteps; ++step) {
            frame(step);
        }
        const Box2dMemoryStats blocks = Box2dRuntime::GetMemoryStats();

        ExpectNoAllocations([&] {
            for (int step = 0; step < kSteadySteps; ++step) {
                frame(step);
            }
        });

        EXPECT_EQ(Box2dRuntime::GetMemoryStats().allocatedBlocks, blocks.allocatedBlocks);
        EXPECT_EQ(renderer->calls.size(), 1u);
        options = before;
        CoreManager::GetRendererManager().SetRenderer({});
    }

    TEST_F(PhysicsAllocationTest, ASteadyDebugDrawWithoutAWorldAllocatesNothing) {
        constexpr StringView kGround = R"(<node name="Ground"><components><component type="TransformComponent" x="100" y="400"/><component type="RigidBodyComponent" bodyType="Static"/>
            <component type="Chain2DColliderComponent"><points><item x="0" y="0"/><item x="100" y="20"/><item x="200" y="0"/></points></component></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, kGround, kBall)));
        IntrusivePtr<RecordingRenderer> renderer = New<RecordingRenderer>();
        CoreManager::GetRendererManager().SetRenderer(renderer);
        PhysicsDebugDrawOptions& options = PhysicsDebugDraw::GetInstance().GetOptions();
        const PhysicsDebugDrawOptions before = options;
        options.enabled = true;
        const auto frame = [this, &renderer] {
            renderer->ClearCalls();
            Main().Draw();
        };
        frame();
        frame();

        ExpectNoAllocations(frame);

        EXPECT_FALSE(Physics().IsBuilt());
        EXPECT_EQ(renderer->calls.size(), 1u);
        options = before;
        CoreManager::GetRendererManager().SetRenderer({});
    }

}  // namespace BECore::Tests
