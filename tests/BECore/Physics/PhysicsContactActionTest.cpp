// The actions a collider names for its contacts: who sends which ActionEvent, with what value, and what a handler may do meanwhile

#include <BECore/Bindings/BindingsComponent.h>
#include <BECore/Bindings/BindingsLibrary.h>
#include <BECore/Physics/PhysicsSceneTestSupport.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/UI/UIVars.h>
#include <Common/Printers.h>
#include <Common/UIInputEvents.h>
#include <Events/InputEvents.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/PhysicsContacts.h>

namespace BECore::Tests {

    namespace {

        /// The top of kBall at rest on the floor
        constexpr float kOnFloor = 360.0f;

        /// A static sensor with the corner of its box at (@p x, 200) and the attributes @p collider of its shape
        String ZoneNode(StringView name, float x, StringView collider) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="200"/><component type="RectComponent" width="200" height="40"/>
                <component type="RigidBodyComponent" bodyType="Static"/><component type="BoxColliderComponent" sensor="true" {}/></components></node>)",
                          name, x, collider);
        }

        /// A ball like kBall with the attributes @p collider of its shape
        String ActingBall(StringView name, float x, float y, StringView collider, StringView body = {}) {
            return BallNode(name, x, y, body, Format(R"(<component type="SphereColliderComponent" {}/>)", collider));
        }

        /// Keeps the actions heard, as "action value"; `react` runs inside the handler, after that
        class ActionRecorder : public SubscriptionHolder {
        public:
            ActionRecorder() {
                Subscribe<InputEvents::ActionEvent, &ActionRecorder::OnAction>(this);
            }

            /// The actions heard since the last call, in their order
            Vector<String> Take() {
                Vector<String> taken = eastl::move(heard);
                heard.clear();
                return taken;
            }

            Vector<String> heard;
            MoveOnlyFunction<void()> react;

        private:
            void OnAction(const InputEvents::ActionEvent& event) {
                heard.push_back(Format("{} {}", event.action.CStr(), event.value.CStr()));
                if (react) {
                    react();
                }
            }
        };

        /// Counts the contact events, and runs `react` in the handler of each
        class ContactEventSpy : public SubscriptionHolder {
        public:
            ContactEventSpy() {
                Subscribe<PhysicsContactEvent, &ContactEventSpy::OnContact>(this);
            }

            int count = 0;
            MoveOnlyFunction<void(const PhysicsContactEvent&)> react;

        private:
            void OnContact(const PhysicsContactEvent& event) {
                ++count;
                if (react) {
                    react(event);
                }
            }
        };

        class PhysicsContactActionTest : public PhysicsSceneTest {
        protected:
            void TearDown() override {
                // Gives back what a case with bindings installed: the UI variables and the scene manager
                CoreManager::GetUIVars().Clear();
                EngineEnvironment::UseSceneManager({});
                PhysicsSceneTest::TearDown();
            }

            /// Steps until something is heard, and gives what that step sent
            Vector<String> StepToAction() {
                for (int i = 0; i < kSettleSteps && _actions.heard.empty(); ++i) {
                    Step();
                }
                return _actions.Take();
            }

            ActionRecorder _actions;
        };

    }  // namespace

    TEST_F(PhysicsContactActionTest, ASensorSendsItsActionOncePerEntryAndOncePerLeave) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld, kFloor, ZoneNode("Zone", 300.0f, R"(enterAction="In" exitAction="Out")"), kBall)));
        for (int entry = 0; entry < 2; ++entry) {
            EXPECT_EQ(StepToAction(), (Vector<String>{"In Ball"}));
            Step(3);
            EXPECT_TRUE(_actions.heard.empty()) << "nothing while the ball is inside";
            EXPECT_EQ(StepToAction(), (Vector<String>{"Out Ball"}));
            Step(2 * kStepsPerSecond);
            EXPECT_TRUE(_actions.heard.empty()) << "nothing while the ball rests";
            Require(Node("Ball").FindTransform()).SetPosition2D({380.0f, 100.0f});
        }
    }

    TEST_F(PhysicsContactActionTest, EachSideSendsItsOwnActionNamingTheOtherBodyAndGetsNoContactEvent) {
        constexpr StringView kCart = R"(<node name="Cart"><components><component type="TransformComponent" x="380" y="200"/><component type="RectComponent" width="40" height="40"/>
            <component type="RigidBodyComponent" bodyType="Static"/></components><children><node name="Wheel"><components><component type="TransformComponent"/>
            <component type="RectComponent" width="40" height="40"/><component type="SphereColliderComponent" enterAction="Seen"/></components></node></children></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, ZoneNode("Zone", 300.0f, R"(enterAction="In")"), kCart)));
        ContactEventSpy events;
        EXPECT_EQ(StepToAction(), (Vector<String>{"In Cart", "Seen Zone"}));
        EXPECT_EQ(events.count, 0);
    }

    TEST_F(PhysicsContactActionTest, TheActionNamesTheNodeOfTheColliderAndItsValueTheOtherBody) {
        constexpr StringView kCart = R"(<node name="Cart"><components><component type="TransformComponent" x="380" y="200"/><component type="RectComponent" width="40" height="40"/>
            <component type="RigidBodyComponent" bodyType="Static"/></components><children><node name="Wheel"><components><component type="TransformComponent"/>
            <component type="RectComponent" width="40" height="40"/><component type="SphereColliderComponent" enterAction="Seen"/></components></node></children></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, ZoneNode("Zone", 300.0f, R"(enterAction="In")"), kCart)));
        ActionLog actions;

        EXPECT_EQ(StepToAction(), (Vector<String>{"In Cart", "Seen Zone"}));

        ASSERT_EQ(actions.Total(), 2u);
        EXPECT_EQ(actions.All()[0].node, Node("Zone").GetNodeId());
        EXPECT_EQ(actions.All()[1].node, Require(FindNodeBelow(Node("Cart"), "Wheel")).GetNodeId()) << "the collider's node, not its body's";
    }

    TEST_F(PhysicsContactActionTest, OnlyAHitNoSlowerThanTheMinimumSendsTheHitAction) {
        // The balls that fall 260 units land at about 700 per second; the low one is slower than the world reports
        const String fast = ActingBall("Fast", 380.0f, 100.0f, R"(hitAction="Thud" hitActionMinSpeed="500")");
        const String deaf = ActingBall("Deaf", 100.0f, 100.0f, R"(hitAction="Never" hitActionMinSpeed="1000")");
        const String low = ActingBall("Low", 600.0f, kOnFloor - 2.0f, R"(hitAction="LowThud")");
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}", kWorld, kFloor, fast, deaf, low)));
        Step(3 * kStepsPerSecond);
        EXPECT_EQ(_actions.Take(), (Vector<String>{"Thud Floor"}));
    }

    TEST_F(PhysicsContactActionTest, AMinimumBelowZeroCountsAsZeroAndOneThatIsNoNumberSendsNothing) {
        const String below = ActingBall("Below", 380.0f, 100.0f, R"(hitAction="Thud" hitActionMinSpeed="-5")");
        const String none = ActingBall("None", 100.0f, 100.0f, R"(hitAction="Never" hitActionMinSpeed="nan")");
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld, kFloor, below, none)));
        const ContentFindings findings = Validate();
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Warning, "Below", "hitActionMinSpeed", "counts as 0"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Warning, "None", "hitActionMinSpeed", "not a number"), 1u);
        Step(2 * kStepsPerSecond);
        EXPECT_EQ(_actions.Take(), (Vector<String>{"Thud Floor"}));
    }

    TEST_F(PhysicsContactActionTest, AWriteOfAnActionByNameRemakesNoShapeAndTheLeaveSendsTheNewName) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, ZoneNode("Zone", 300.0f, R"(enterAction="In" exitAction="Out")"), BallNode("Inside", 380.0f, 200.0f, R"(bodyType="Static")"))));
        EXPECT_EQ(StepToAction(), (Vector<String>{"In Inside"}));

        BoxColliderComponent& zone = Component<BoxColliderComponent>("Zone");
        const auto write = [&zone](StringView field, const PropertyValue& value) {
            ASSERT_TRUE(SetProperty(TypedRef::Of(zone), field, value, {.allowInterning = true}).has_value()) << String(field).c_str();
            zone.OnPropertyWritten(field);
        };
        ASSERT_NO_FATAL_FAILURE(write("enterAction", PropertyValue(String("Entered"))));
        ASSERT_NO_FATAL_FAILURE(write("exitAction", PropertyValue(String("Gone"))));
        ASSERT_NO_FATAL_FAILURE(write("hitAction", PropertyValue(String("Thud"))));
        ASSERT_NO_FATAL_FAILURE(write("hitActionMinSpeed", PropertyValue(10.0)));
        Step(3);
        EXPECT_TRUE(_actions.heard.empty());

        Require(Node("Inside").FindTransform()).SetPosition2D({600.0f, 100.0f});
        EXPECT_EQ(StepToAction(), (Vector<String>{"Gone Inside"}));
    }

    TEST_F(PhysicsContactActionTest, AHandlerOfTheContactEventThatRemovesItsNodeLeavesThatSidesActionUnsent) {
        ASSERT_NO_FATAL_FAILURE(Load(
            Format("{}{}{}", kWorld, ZoneNode("Zone", 300.0f, R"(reportContacts="true" enterAction="In")"), ActingBall("Inside", 380.0f, 200.0f, R"(enterAction="Seen")", R"(bodyType="Static")"))));
        ContactEventSpy events;
        events.react = [this](const PhysicsContactEvent& event) { Main().GetRootNode().RemoveChild(event.self.node.Get()); };
        Step();
        EXPECT_EQ(events.count, 1);
        EXPECT_EQ(_actions.Take(), (Vector<String>{"Seen Zone"}));
    }

    TEST_F(PhysicsContactActionTest, AHandlerOfAnActionThatRemovesTheWorldEndsTheDelivery) {
        const String zones = Format("{}{}", ZoneNode("Left", 200.0f, R"(enterAction="In")"), ZoneNode("Right", 390.0f, R"(enterAction="In")"));
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, zones, ActingBall("Inside", 380.0f, 200.0f, R"(enterAction="Seen")", R"(bodyType="Static")"))));
        _actions.react = [this] { Main().GetRootNode().RemoveChild(&Node("World")); };
        Step();
        EXPECT_EQ(_actions.Take().size(), 1u);
        EXPECT_FALSE(Physics().IsBuilt());
    }

    TEST_F(PhysicsContactActionTest, ABindingHearsWhoEnteredASensor) {
        constexpr StringView kLogic = R"(<node name="Logic"><components><component type="BindingsComponent"/></components></node>)";
        XmlDeserializer reader;
        ASSERT_TRUE(reader.LoadFromString(R"(<Bindings><context ui="BindingUi"/><bindings>
            <binding on="ActionEvent" when="event.action == 'Goal'" call="ui.SetVar" args="'goal', event.value"/>
        </bindings></Bindings>)"));
        const auto linked = ReadBindings(reader, "goal.xml");
        ASSERT_TRUE(linked.has_value());
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}", kWorld, kFloor, ZoneNode("Zone", 300.0f, R"(enterAction="Goal")"), kBall, kLogic)));
        EngineEnvironment::UseSceneManager(_manager);
        Component<BindingsComponent>("Logic").Use(*linked);

        EXPECT_EQ(StepToAction(), (Vector<String>{"Goal Ball"}));
        EXPECT_EQ(CoreManager::GetUIVars().Get("goal"_intern), "Ball");
    }

}  // namespace BECore::Tests
