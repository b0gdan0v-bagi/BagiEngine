// A steady frame of a physics scene: no allocation, and no block of Box2D from the heap

#include <BECore/Physics/PhysicsSceneTestSupport.h>
#include <BECore/Renderer/RendererManager.h>
#include <Common/AllocCheck.h>
#include <Common/RecordingRenderer.h>
#include <Events/InputEvents.h>
#include <Physics/Box2dRuntime.h>
#include <Physics/Components/DistanceJointComponent.h>
#include <Physics/Components/PrismaticJointComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/SphereColliderComponent.h>
#include <Physics/PhysicsDebugDraw.h>

namespace BECore::Tests {

    namespace {

        constexpr int kSteadySteps = kStepsPerSecond;

        /// A static body without a shape and a ball below it, joined by a @p type; far to the right of what collides
        String JointedPair(StringView type, StringView name, float x, StringView attributes = {}, StringView children = {}) {
            return Format(R"({}{}<node name="{}"><components><component type="{}" bodyA="{}Post" bodyB="{}Ball" {}><anchorB x="0" y="-60"/>{}</component></components></node>)",
                          BallNode(Format("{}Post", name), x, 100.0f, R"(bodyType="Static")", {}), BallNode(Format("{}Ball", name), x, 160.0f), name, type, name, name, attributes, children);
        }

        class ContactCounter : public SubscriptionHolder {
        public:
            ContactCounter() {
                Subscribe<PhysicsContactEvent, &ContactCounter::OnContact>(this);
                Subscribe<TouchEvent, &ContactCounter::OnTouch>(this);  // a step that also has someone to tell must stay free of the heap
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

            void OnTouch(const TouchEvent& /*event*/) {}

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

        constexpr size_t kChurnColumns = 24;
        constexpr size_t kChurnBalls = 2 * kChurnColumns;
        constexpr float kChurnRadius = 10.0f;
        constexpr uint32_t kChurnThreads = 4;

        /// Balls made from code in stacks of two on the floor of kFloor, replaced in the order they were made
        class BallRing {
        public:
            explicit BallRing(SceneNode& parent) : _parent(parent) {
                _balls.resize(kChurnBalls);
                for (size_t slot = 0; slot < kChurnBalls; ++slot) {
                    Make(slot);
                }
            }

            /// Removes the @p count oldest and makes as many anew, each where the one it replaces was laid
            void Churn(size_t count) {
                for (size_t i = 0; i < count; ++i) {
                    IntrusivePtr<SceneNode>& ball = _balls[(_oldest + i) % kChurnBalls];
                    _parent.RemoveChild(ball.Get());
                    ball = nullptr;
                }
                for (size_t i = 0; i < count; ++i) {
                    Make((_oldest + i) % kChurnBalls);
                }
                _oldest = (_oldest + count) % kChurnBalls;
            }

        private:
            void Make(size_t slot) {
                IntrusivePtr<SceneNode> node = _parent.AddChild("Ball"_intern);
                IntrusivePtr<TransformComponent> transform = BECore::New<TransformComponent>();
                // Slots next to each other are one stack, so a stack is replaced whole
                const float x = 20.0f + static_cast<float>(slot / 2) * 3.0f * kChurnRadius;
                const float y = 400.0f - static_cast<float>(1 + 2 * (slot % 2)) * kChurnRadius;
                transform->SetPosition2D({x, y});
                node->AddComponent(transform);
                node->AddComponent(BECore::New<RigidBodyComponent>());
                IntrusivePtr<SphereColliderComponent> sphere = BECore::New<SphereColliderComponent>();
                sphere->SetRadius(kChurnRadius);
                node->AddComponent(sphere);
                _balls[slot] = eastl::move(node);
            }

            SceneNode& _parent;
            Vector<IntrusivePtr<SceneNode>> _balls;
            size_t _oldest = 0;
        };

        class PhysicsAllocationTest : public PhysicsSceneTest {
        protected:
            /// A scene whose steady step holds every kind of work: bodies awake and asleep, a kinematic body, a body under a parent, a teleport,
            /// a sensor entered and left, a ball that hits as it bounces, both reporting and sending actions, and a joint of each kind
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
                const String joints = Format("{}{}{}{}", JointedPair("RevoluteJointComponent", "Hinge", 1200.0f),
                                             JointedPair("PrismaticJointComponent", "Slider", 1400.0f, R"(enableMotor="true" maxMotorForce="10")", R"(<axis x="1"/>)"),
                                             JointedPair("DistanceJointComponent", "Rod", 1600.0f), JointedPair("WeldJointComponent", "Weld", 1800.0f));
                ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}{}{}{}{}{}", kWorld, kFloor, BallNode("Awake", 200.0f, 360.0f, R"(sleepAllowed="false")"), BallNode("Asleep", 380.0f, 360.0f), kTurner,
                                                    group, BallNode("Dragged", 500.0f, 100.0f, R"(gravityScale="0" sleepAllowed="false")"), kZone, bouncer, joints)));
                // Box2D grows a list of a worker the first time that worker finds a new pair, and which one does is up to the scheduler
                Physics().SetThreadCount(1);
            }

            /// Replaces @p perStep balls ahead of every step of a world of @p threads. Box2D asks for blocks all along (the island of a new body, what falls
            /// asleep), so once the churn has been at its peaks every one of them has to be one it gave back
            void CheckSteadyChurn(size_t perStep, bool fallsAsleep, uint32_t threads) {
                ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld, kFloor)));
                Physics().SetThreadCount(threads);
                BallRing balls(Main().GetRootNode());
                size_t ended = 0;
                const auto frame = [&] {
                    balls.Churn(perStep);
                    Step();
                    ended += Physics().GetContacts(PhysicsContactKind::EndTouch).size();
                };
                for (int step = 0; step < kSettleSteps; ++step) {
                    frame();
                }
                ASSERT_EQ(Physics().GetThreadCount(), threads);
                const Box2dMemoryStats before = Box2dRuntime::GetMemoryStats();
                ended = 0;

                ExpectNoAllocations([&] {
                    for (int step = 0; step < kSteadySteps; ++step) {
                        frame();
                    }
                });

                const Box2dMemoryStats after = Box2dRuntime::GetMemoryStats();
                EXPECT_GT(after.allocatedBlocks, before.allocatedBlocks);
                EXPECT_EQ(after.heapBlocks, before.heapBlocks);
                EXPECT_EQ(Counters().bodyCount, static_cast<int>(kChurnBalls) + 1);
                EXPECT_GT(Counters().contactCount, 0);
                EXPECT_GT(ended, 0u);
                EXPECT_EQ(b2World_GetAwakeBodyCount(World()) < static_cast<int>(kChurnBalls), fallsAsleep);
            }

            /// What the outside does in one step: nodes of bodies are put elsewhere, one that of a joint, and joints are written
            void Drag(int step) {
                const float other = static_cast<float>(step % 2);
                Component<TransformComponent>("Dragged").SetPosition2D({500.0f + other * 10.0f, 100.0f});
                Component<TransformComponent>("WeldPost").SetPosition2D({1800.0f + other * 4.0f, 100.0f});
                Component<PrismaticJointComponent>("Slider").SetMotorSpeed(50.0f - other * 100.0f);
                Component<DistanceJointComponent>("Rod").SetLength(60.0f + other * 10.0f);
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
        EXPECT_EQ(Counters().jointCount, 4);
        for (const PhysicsContactKind kind : {PhysicsContactKind::SensorBegin, PhysicsContactKind::SensorEnd, PhysicsContactKind::BeginTouch, PhysicsContactKind::EndTouch, PhysicsContactKind::Hit}) {
            EXPECT_GT(contacts.Count(kind), 0) << EnumUtils<PhysicsContactKind>::ToString(kind).data();
        }
        EXPECT_GT(actions.entered, 0);
        EXPECT_GT(actions.left, 0);
        EXPECT_GT(actions.hit, 0);
    }

    TEST_F(PhysicsAllocationTest, AChurnOfAwakeBodiesAllocatesNothing) {
        // So many a step that no ball grows old enough to sleep
        CheckSteadyChurn(4, false, 1);
    }

    TEST_F(PhysicsAllocationTest, AChurnAmongSleepingBodiesAllocatesNothing) {
        // So few that a stack falls asleep before it is replaced
        CheckSteadyChurn(1, true, 1);
    }

    TEST_F(PhysicsAllocationTest, AChurnOnSeveralThreadsAllocatesNothing) {
        if (!Thread::kAvailable) {
            GTEST_SKIP() << "a single-thread build steps every world on one thread";
        }
        // The workers of the step take and give back blocks too
        CheckSteadyChurn(1, true, kChurnThreads);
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
        // Refused values of the world: with no world built the draw reads its scale from the component on every frame
        constexpr StringView kRefusingWorld = R"(<node name="World"><components><component type="PhysicsWorld2DComponent" unitsPerMeter="0"><gravity x="nan" y="0"/></component></components></node>)";
        constexpr StringView kGround = R"(<node name="Ground"><components><component type="TransformComponent" x="100" y="400"/><component type="RigidBodyComponent" bodyType="Static"/>
            <component type="Chain2DColliderComponent"><points><item x="0" y="0"/><item x="100" y="20"/><item x="200" y="0"/></points></component></components></node>)";
        const String refused = Format("{}{}{}", BallNode("NoPlace", 100.0f, 100.0f, {}, R"(<component type="SphereColliderComponent"><offset x="nan" y="0"/></component>)"),
                                      BallNode("Massless", 200.0f, 100.0f, {}, R"(<component type="Chain2DColliderComponent"><points><item x="0" y="0"/><item x="50" y="0"/></points></component>)"),
                                      BallNode("Flat", 300.0f, 100.0f, {}, R"(<component type="Polygon2DColliderComponent"><points><item x="0" y="0"/><item x="50" y="0"/></points></component>)"));
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kRefusingWorld, kGround, kBall, refused)));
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
