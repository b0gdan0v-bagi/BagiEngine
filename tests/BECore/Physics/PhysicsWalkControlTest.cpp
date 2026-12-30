// The control method walk_to (Physics/PhysicsWalkControl) over a scene that is stepped as the application steps it

#include <BECore/Control/ControlService.h>
#include <BECore/Control/ControlTouches.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/Scene/Origin/OriginShiftComponent.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>
#include <Physics/Components/CharacterControllerComponent.h>
#include <Physics/PhysicsWalkControl.h>
#include <cmath>

namespace BECore::Tests {

    namespace {

        /// The radius and half a metre of the hero, and the room a character keeps around it
        constexpr float kDefaultReach = 0.82f;
        constexpr int kMostCycles = 100 * kStepsPerSecond;

        String HeroNode() {
            return R"(<node name="Hero"><components><component type="TransformComponent" y="0.9"/><component type="CharacterControllerComponent"/>
                <component type="CapsuleColliderComponent" radius="0.3" height="1.8"/></components></node>)";
        }

        String ShopNode(float x, float z = 0.0f) {
            return Format(R"(<node name="Shop"><components><component type="TransformComponent" x="{}" z="{}"/></components></node>)", x, z);
        }

        /// A wall across the way from the origin along X, at x = 3, from z = -3 to 3
        String Wall() {
            return StaticBox3D("Wall", {3.0f, 1.0f, 0.0f}, {0.4f, 2.0f, 6.0f});
        }

        /// The parameter is the clock: the manual one makes a frame only for a call that waits
        class PhysicsWalkControlTest : public PhysicsContactScene3DTest, public ::testing::WithParamInterface<bool> {
        protected:
            void SetUp() override {
                PhysicsContactScene3DTest::SetUp();
                CoreManager::GetPlaySession().Reset();
                service.SetManualClock(GetParam());
                RegisterPhysicsWalkControl(service);
                agent = service.OpenLocalClient("agent");
            }

            void TearDown() override {
                CoreManager::GetPlaySession().Reset();
                EngineEnvironment::UseSceneManager({});
                PhysicsContactScene3DTest::TearDown();
            }

            /// The floor, the hero and @p nodes, stepped once so that the character is there
            void LoadOnFloor(StringView nodes = {}) {
                ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, ContactFloor3D(), HeroNode(), nodes)));
                EngineEnvironment::UseSceneManager(_manager);
                Step();
            }

            CharacterControllerComponent& Hero() const {
                return Component<CharacterControllerComponent>("Hero");
            }

            Vec3 At() const {
                return Require(Node("Hero").FindTransform()).GetPosition();
            }

            float DistanceTo(float x, float z = 0.0f) const {
                return std::hypot(x - At().x, z - At().z);
            }

            /// Game time of a frame: the real clock measures its own, the manual one takes what the call asks
            double FrameSeconds() const {
                return GetParam() ? kDefaultStepSeconds : static_cast<double>(kStep);
            }

            /// One iteration of the application's loop
            void Cycle() {
                service.Drain();
                if (!GetParam() || service.IsStepDue()) {
                    CoreManager::GetTime().Advance(static_cast<float>(GetParam() ? service.GetStepSeconds() : FrameSeconds()));
                    _manager->UpdateAll();
                    service.EndFrame();
                }
            }

            void Start(StringView params) {
                reply = {};
                service.Post(MakeRequestText(1, "walk_to", params), [this](const String& text) { reply = ControlReply(StringView(text.c_str(), text.size())); }, agent);
                Cycle();
            }

            void CycleFor(int cycles) {
                for (int i = 0; i < cycles; ++i) {
                    Cycle();
                }
            }

            /// Cycles until the walk_to under way answers; @p each runs before every cycle
            template <typename TEach>
            void Finish(const TEach& each) {
                for (int i = 0; i < kMostCycles && reply.Text().empty(); ++i) {
                    each();
                    Cycle();
                }
                ASSERT_FALSE(reply.Text().empty()) << "no answer";
            }

            void Finish() {
                Finish([] {});
            }

            JsonView Call(StringView params) {
                Start(params);
                Finish();
                return reply.Result();
            }

            void ExpectInterrupted() {
                ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
                EXPECT_EQ(BoolOf(reply.Result(), "arrived"), Optional<bool>(false));
                EXPECT_EQ(StringOf(reply.Result(), "reason"), "interrupted");
            }

            ControlService service;
            IntrusivePtr<ControlClient> agent;
            ControlReply reply;
        };

        INSTANTIATE_TEST_SUITE_P(Clocks, PhysicsWalkControlTest, ::testing::Bool(), [](const auto& info) { return info.param ? "Manual" : "Real"; });

    }  // namespace

    TEST_P(PhysicsWalkControlTest, WalksToANodeAndAnswersWhenItIsThere) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Format("{}{}", Wall(), ShopNode(6.0f))));
        const JsonView answer = Call(R"({"node":"Hero","target":"Shop"})");

        ASSERT_TRUE(answer.IsObject()) << reply.Text().data();
        EXPECT_EQ(BoolOf(answer, "arrived"), Optional<bool>(true));
        EXPECT_FALSE(answer.Find("reason").has_value());
        EXPECT_LE(NumberOf(answer, "distance"), kDefaultReach);
        EXPECT_NEAR(NumberOf(answer, "distance"), DistanceTo(6.0f), 0.001);
        EXPECT_NEAR(NumberOf(MemberOf(answer, "position"), "x"), At().x, 0.001);
        // Round the wall is some 9 m at 4 m/s
        const double frames = NumberOf(answer, "frames");
        EXPECT_GT(frames, 1.5 * kStepsPerSecond);
        EXPECT_LT(frames, 3.0 * kStepsPerSecond);
        EXPECT_NEAR(NumberOf(answer, "seconds"), frames * FrameSeconds(), 0.001);
        EXPECT_EQ(NumberOf(answer, "frame"), static_cast<double>(CoreManager::GetTime().GetFrameCount()));
        const auto& touches = service.Touches();
        ASSERT_EQ(touches.Size(), 1u);
        EXPECT_EQ(touches.At(0).nodeId, Node("Hero").GetRuntimeId());
    }

    TEST_P(PhysicsWalkControlTest, WalksToAPointAtTheSpeedAndReachGiven) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor());

        const JsonView answer = Call(R"({"node":"Hero","to":{"x":4,"y":0,"z":0},"speed":2,"reach":0.1})");

        ASSERT_EQ(BoolOf(answer, "arrived"), Optional<bool>(true)) << reply.Text().data();
        EXPECT_LE(DistanceTo(4.0f), 0.1f);
        EXPECT_NEAR(NumberOf(answer, "seconds"), 3.9 / 2.0, 0.1);
    }

    TEST_P(PhysicsWalkControlTest, APointMovesWithAnOriginShiftInTheMiddleOfTheWalk) {
        constexpr float kShift = 16.0f;
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(R"(<node name="Focus"><components><component type="TransformComponent"/>
            <component type="OriginShiftComponent" shiftDistance="10"/></components></node>)"));
        Start(R"({"node":"Hero","to":{"x":6,"y":0,"z":0}})");
        CycleFor(kStepsPerSecond / 4);

        Component<TransformComponent>("Focus").SetPosition({kShift, 0.0f, 0.0f});
        Finish();

        ASSERT_EQ(Main().GetOrigin().x, static_cast<double>(kShift));
        ASSERT_EQ(BoolOf(reply.Result(), "arrived"), Optional<bool>(true)) << reply.Text().data();
        EXPECT_LE(NumberOf(reply.Result(), "distance"), kDefaultReach);
        EXPECT_LE(DistanceTo(6.0f - kShift), kDefaultReach);
    }

    TEST_P(PhysicsWalkControlTest, ATargetThatMovesIsWalkedToWhereItNowIsAndNotSearchedForEveryFrame) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(ShopNode(5.0f)));
        auto& shop = Component<TransformComponent>("Shop");
        // Too slow to catch the target while it moves
        Start(R"({"node":"Hero","target":"Shop","speed":1})");

        uint32_t serial = Hero().FindWalk()->serial;
        int searches = 0;
        float z = 0.0f;
        for (int i = 0; i < 2 * kStepsPerSecond; ++i) {
            z += 2.0f * kStep;
            shop.SetPosition({5.0f, 0.0f, z});
            Cycle();
            const uint32_t now = Hero().FindWalk()->serial;
            searches += now != serial ? 1 : 0;
            serial = now;
        }
        EXPECT_GE(searches, 2);
        EXPECT_LE(searches, 4);
        shop.SetPosition({-4.0f, 0.0f, 3.0f});
        ASSERT_TRUE(reply.Text().empty());
        Finish();

        ASSERT_EQ(BoolOf(reply.Result(), "arrived"), Optional<bool>(true)) << reply.Text().data();
        EXPECT_LE(DistanceTo(-4.0f, 3.0f), kDefaultReach);
    }

    TEST_P(PhysicsWalkControlTest, AnAskThatCannotBeDoneFailsWithItsCodeAndLeavesNoWalk) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(ShopNode(5.0f)));

        const auto expectError = [this](StringView params, StringView code) {
            Start(params);
            Finish();
            EXPECT_FALSE(reply.IsOk()) << params.data();
            EXPECT_EQ(reply.ErrorCode(), code) << params.data() << ": " << reply.ErrorMessage().c_str();
            EXPECT_EQ(Hero().GetWalkState(), CharacterWalkState::Idle) << params.data();
        };
        for (const StringView params : {R"({"target":"Shop"})", R"({"node":"Hero"})", R"({"node":"Hero","target":"Shop","to":{"x":1,"y":0,"z":0}})", R"({"node":"Hero","to":{"x":1,"y":0}})",
                                        R"({"node":"Hero","target":"Shop","speed":-1})", R"({"node":"Hero","target":"Shop","speed":1e9})", R"({"node":"Hero","target":"Shop","reach":"near"})",
                                        R"({"node":"Hero","target":"Shop","timeout":0})", R"({"node":"Hero","target":"Shop","timeout":61})", R"({"node":"Hero","target":"Shop","walker":1})"}) {
            expectError(params, "invalid_params");
        }
        expectError(R"({"node":"Nobody","target":"Shop"})", "node_not_found");
        expectError(R"({"node":"Hero","target":"Nobody"})", "node_not_found");
        expectError(R"({"node":"Floor","target":"Shop"})", "not_walker");
        expectError(R"({"node":"Hero","to":{"x":40,"y":0,"z":0}})", "no_path");
        EXPECT_NE(reply.ErrorMessage().find("came within 3"), String::npos) << reply.ErrorMessage().c_str();

        CoreManager::GetPlaySession().BeginEditing();
        expectError(R"({"node":"Hero","target":"Shop"})", "no_active_app");
    }

    TEST_P(PhysicsWalkControlTest, ATargetAboveTheWalkerIsRefusedWithTheHeightNamed) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor());
        Call(R"({"node":"Hero","to":{"x":2,"y":2.5,"z":0},"reach":2})");
        EXPECT_EQ(reply.ErrorCode(), "no_path") << reply.Text().data();
        EXPECT_NE(reply.ErrorMessage().find("height of the ground"), String::npos) << reply.ErrorMessage().c_str();
    }

    TEST_P(PhysicsWalkControlTest, ACharacterTheStepHasNotMadeYetIsNoWalker) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, ContactFloor3D(), HeroNode())));
        EngineEnvironment::UseSceneManager(_manager);

        Start(R"({"node":"Hero","to":{"x":3,"y":0,"z":0}})");

        EXPECT_EQ(reply.ErrorCode(), "not_walker") << reply.Text().data();
    }

    TEST_P(PhysicsWalkControlTest, AWayClosedOnTheWayEndsStuck) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor());
        Start(R"({"node":"Hero","to":{"x":8,"y":0,"z":0}})");
        CycleFor(kStepsPerSecond / 4);

        // From one edge of the floor to the other
        Insert(StaticBox3D("Fence", {4.0f, 1.0f, 0.0f}, {0.4f, 2.0f, 21.0f}));
        Finish();

        EXPECT_EQ(reply.ErrorCode(), "walk_stuck") << reply.Text().data();
        EXPECT_EQ(Hero().GetWalkState(), CharacterWalkState::Idle);
    }

    TEST_P(PhysicsWalkControlTest, AWalkOverItsTimeoutStopsAndTheNextCallGoesOnFromThere) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor());

        Start(R"({"node":"Hero","to":{"x":6,"y":0,"z":0},"speed":1,"timeout":2})");
        Finish();
        EXPECT_EQ(reply.ErrorCode(), "walk_timeout") << reply.Text().data();
        EXPECT_EQ(Hero().GetWalkState(), CharacterWalkState::Idle);
        EXPECT_NEAR(At().x, 2.0f, 0.1f);

        const JsonView answer = Call(R"({"node":"Hero","to":{"x":6,"y":0,"z":0}})");
        ASSERT_EQ(BoolOf(answer, "arrived"), Optional<bool>(true)) << reply.Text().data();
        EXPECT_LT(NumberOf(answer, "seconds"), 1.2);
    }

    TEST_P(PhysicsWalkControlTest, AWalkTheGameStopsOrReplacesIsInterrupted) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor());
        constexpr StringView kParams = R"({"node":"Hero","to":{"x":8,"y":0,"z":0}})";

        Start(kParams);
        CycleFor(10);
        ASSERT_TRUE(reply.Text().empty());
        Hero().StopWalk();
        Finish();
        ExpectInterrupted();

        Start(kParams);
        CycleFor(10);
        ASSERT_TRUE(Hero().WalkTo({-5.0f, 0.0f, 0.0f}));
        Finish();
        ExpectInterrupted();
        EXPECT_EQ(Hero().GetWalkState(), CharacterWalkState::Walking) << "the walk that took over goes on";
    }

    TEST_P(PhysicsWalkControlTest, ATargetOrWalkerThatLeavesInterrupts) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(ShopNode(8.0f)));

        Start(R"({"node":"Hero","target":"Shop"})");
        CycleFor(10);
        Require(Node("Shop").GetParent()).RemoveChild(&Node("Shop"));
        Finish();
        ExpectInterrupted();
        EXPECT_EQ(Hero().GetWalkState(), CharacterWalkState::Idle) << "nothing is left to walk to";

        Start(R"({"node":"Hero","to":{"x":8,"y":0,"z":0}})");
        CycleFor(10);
        Require(Node("Hero").GetParent()).RemoveChild(&Node("Hero"));
        Finish();
        ExpectInterrupted();
        EXPECT_FALSE(reply.Result().Find("position").has_value());
        EXPECT_FALSE(reply.Result().Find("distance").has_value());
    }

    TEST_P(PhysicsWalkControlTest, ASwitchOfTheSceneInterruptsAndStopsTheWalk) {
        ASSERT_NO_FATAL_FAILURE(LoadXml(Format(R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>{}{}{}</nodes></scene>
            <scene type="Scene" name="Other"><nodes/></scene></scenes></SceneManager>)",
                                               kWorld3D, ContactFloor3D(), HeroNode())));
        _manager->SetActiveScene("Main"_intern);
        EngineEnvironment::UseSceneManager(_manager);
        Step();
        Start(R"({"node":"Hero","to":{"x":8,"y":0,"z":0}})");
        CycleFor(10);

        _manager->SetActiveScene("Other"_intern);
        Finish();

        ExpectInterrupted();
        EXPECT_EQ(Hero().GetWalkState(), CharacterWalkState::Idle) << "it does not set off again when the scene comes back";
    }

}  // namespace BECore::Tests
