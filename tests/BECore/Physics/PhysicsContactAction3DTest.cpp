// The actions and events a 3D collider gets for its touches and hits: who sends which ActionEvent, with what value, and what a handler may do meanwhile

#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <Common/Printers.h>
#include <Events/InputEvents.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/SphereColliderComponent.h>

namespace BECore::Tests {

    namespace {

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

        /// Keeps what the contact events said, as "kind self>other", and the normals of the first side to the second; `react` runs inside the handler
        class ContactEventSpy : public SubscriptionHolder {
        public:
            ContactEventSpy() {
                Subscribe<PhysicsContactEvent, &ContactEventSpy::OnContact>(this);
            }

            /// The events heard since the last call, sorted
            Vector<String> Take() {
                Vector<String> taken = eastl::move(heard);
                heard.clear();
                eastl::sort(taken.begin(), taken.end());
                return taken;
            }

            Vector<String> heard;
            Vector<float> normals;  // y of each event's normal, as told
            MoveOnlyFunction<void(const PhysicsContactEvent&)> react;

        private:
            void OnContact(const PhysicsContactEvent& event) {
                heard.push_back(Format("{} {}>{}", EnumUtils<PhysicsContactKind>::ToString(event.kind).data(), event.self.node->GetName().CStr(), event.other.node->GetName().CStr()));
                normals.push_back(event.normal.y);
                if (react) {
                    react(event);
                }
            }
        };

        class PhysicsContactAction3DTest : public PhysicsContactScene3DTest {
        protected:
            void TearDown() override {
                PhysicsContactScene3DTest::TearDown();
            }

            /// Steps until something is heard, and gives what that step sent
            Vector<String> StepToAction() {
                for (int i = 0; i < 5 * kStepsPerSecond && _actions.heard.empty(); ++i) {
                    Step();
                }
                return _actions.Take();
            }

            ActionRecorder _actions;
        };

    }  // namespace

    TEST_F(PhysicsContactAction3DTest, EachSideSendsItsOwnActionNamingTheOtherBodyForABeginAndAnEnd) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, ContactFloor3D(R"(enterAction="FloorIn")"), ContactBall3D("Ball", 0.0f, 3.0f, R"(enterAction="In" exitAction="Out")"))));
        EXPECT_EQ(StepToAction(), (Vector<String>{"FloorIn Ball", "In Floor"}));
        Step(3);
        EXPECT_TRUE(_actions.heard.empty()) << "nothing while the ball rests";

        Require(Node("Ball").FindTransform()).SetPosition({0.0f, 3.0f, 0.0f});
        EXPECT_EQ(StepToAction(), (Vector<String>{"Out Floor"}));
    }

    TEST_F(PhysicsContactAction3DTest, OnlyAReportingColliderIsToldAndTheNormalPointsAwayFromIt) {
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}{}", kWorld3D, ContactFloor3D(R"(reportContacts="true")"), ContactBall3D("Told", -3.0f, 0.5f, R"(reportContacts="true")"), ContactBall3D("Silent", 3.0f, 0.5f))));
        ContactEventSpy events;
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::BeginTouch, 4));
        EXPECT_EQ(events.Take(), (Vector<String>{"BeginTouch Floor>Silent", "BeginTouch Floor>Told", "BeginTouch Told>Floor"}));
        ASSERT_EQ(events.normals.size(), 3u);
        // Ball above the floor: from the ball the normal points down, from the floor up
        EXPECT_NEAR(*eastl::min_element(events.normals.begin(), events.normals.end()), -1.0f, 1.0e-2f);
        EXPECT_NEAR(*eastl::max_element(events.normals.begin(), events.normals.end()), 1.0f, 1.0e-2f);

        // The flag is no part of the shape
        Component<SphereColliderComponent>("Told").OnPropertyWritten("reportContacts");
        Step();
        EXPECT_TRUE(events.Take().empty());

        // A shape made anew is out and in again, in this order
        Component<SphereColliderComponent>("Silent").OnPropertyWritten("friction");
        Step();
        ASSERT_EQ(events.heard.size(), 2u);
        EXPECT_EQ(events.heard[0], "EndTouch Floor>Silent");
        EXPECT_EQ(events.heard[1], "BeginTouch Floor>Silent");
    }

    TEST_F(PhysicsContactAction3DTest, ADisabledColliderIsNotToldOfTheEndItMakes) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, ContactFloor3D(), ContactBall3D("Ball", 0.0f, 0.5f, R"(reportContacts="true")"))));
        ContactEventSpy events;
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::BeginTouch, 4));
        events.Take();
        Component<SphereColliderComponent>("Ball").SetEnabled(false);
        Step();
        EXPECT_TRUE(events.Take().empty());
    }

    TEST_F(PhysicsContactAction3DTest, OnlyAHitNoSlowerThanTheMinimumSendsTheHitAction) {
        // The balls that fall 3.5 metres land at about 8 m/s; the low one is slower than the world reports
        const String fast = ContactBall3D("Fast", 0.0f, 4.0f, R"(hitAction="Thud" hitActionMinSpeed="5")");
        const String deaf = ContactBall3D("Deaf", -4.0f, 4.0f, R"(hitAction="Never" hitActionMinSpeed="20")");
        const String low = ContactBall3D("Low", 4.0f, 0.52f, R"(hitAction="LowThud")");
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}", kWorld3D, ContactFloor3D(), fast, deaf, low)));
        Step(3 * kStepsPerSecond);
        EXPECT_EQ(_actions.Take(), (Vector<String>{"Thud Floor"}));
    }

    TEST_F(PhysicsContactAction3DTest, AWriteOfAnActionByNameRemakesNoShapeAndTheEndSendsTheNewName) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, ContactFloor3D(), ContactBall3D("Ball", 0.0f, 0.5f, R"(exitAction="Out")"))));
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::BeginTouch, 4));
        SphereColliderComponent& ball = Component<SphereColliderComponent>("Ball");
        const JPH::Shape* const shape = Physics3D().GetState().colliders.Get(ball).shape.GetPtr();

        ASSERT_TRUE(SetProperty(TypedRef::Of(ball), "exitAction", PropertyValue(String("Gone")), {.allowInterning = true}).has_value());
        ball.OnPropertyWritten("exitAction");
        Step(3);
        EXPECT_EQ(Physics3D().GetState().colliders.Get(ball).shape.GetPtr(), shape);
        EXPECT_TRUE(_actions.heard.empty());

        Require(Node("Ball").FindTransform()).SetPosition({0.0f, 3.0f, 0.0f});
        EXPECT_EQ(StepToAction(), (Vector<String>{"Gone Floor"}));
    }

    TEST_F(PhysicsContactAction3DTest, AHandlerOfTheContactEventThatRemovesItsNodeLeavesThatSidesActionUnsent) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, ContactFloor3D(R"(enterAction="FloorSees")"), ContactBall3D("Ball", 0.0f, 0.5f, R"(reportContacts="true" enterAction="Seen")"))));
        ContactEventSpy events;
        events.react = [this](const PhysicsContactEvent& event) { Main().GetRootNode().RemoveChild(event.self.node.Get()); };
        Step();
        EXPECT_EQ(events.heard.size(), 1u);
        EXPECT_EQ(_actions.Take(), (Vector<String>{"FloorSees Ball"}));
    }

    TEST_F(PhysicsContactAction3DTest, AHandlerOfAnActionThatRemovesTheWorldEndsTheDelivery) {
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}{}", kWorld3D, ContactFloor3D(), ContactBall3D("Left", -3.0f, 0.5f, R"(enterAction="In")"), ContactBall3D("Right", 3.0f, 0.5f, R"(enterAction="In")"))));
        _actions.react = [this] { Main().GetRootNode().RemoveChild(&Node("World3D")); };
        Step();
        EXPECT_EQ(_actions.Take().size(), 1u);
        EXPECT_FALSE(Physics3D().IsBuilt());
    }

}  // namespace BECore::Tests
