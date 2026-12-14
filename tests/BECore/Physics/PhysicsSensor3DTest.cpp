// The sensors of a 3D physics world: what a collider with `sensor` sees come in and go out, who it is told apart from, and what it leaves alone

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
// clang-format on
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <Common/Printers.h>
#include <Events/InputEvents.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/SphereColliderComponent.h>

namespace BECore::Tests {

    namespace {

        constexpr float kRest = 0.05f;  // how far a resting shape may sit from where its sides touch, in metres: Jolt lets shapes overlap by its slop

        /// A static sensor of 4 by 1 by 4 metres centred at (0, @p y, 0), with the attributes @p collider and the content @p inside of its shape
        String Zone(StringView name, float y, StringView collider = {}, StringView inside = {}) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" y="{}"/><component type="RigidBodyComponent" bodyType="Static"/>
                <component type="BoxColliderComponent" sensor="true" {}><size x="4" y="1" z="4"/>{}</component></components></node>)",
                          name, y, collider, inside);
        }

        /// A static ball of radius 0.5 at (@p x, @p y, 0), with the attributes @p collider and the content @p inside of its shape
        String Marker(StringView name, float x, float y, StringView collider = {}, StringView inside = {}) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}"/><component type="RigidBodyComponent" bodyType="Static"/>
                <component type="SphereColliderComponent" radius="0.5" {}>{}</component></components></node>)",
                          name, x, y, collider, inside);
        }

        /// The content of a collider that meets only @p layer
        String MaskOf(StringView layer) {
            return Format(R"(<collisionMask><item value="{}"/></collisionMask>)", layer);
        }

        /// Keeps the actions heard, as "action value"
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

        private:
            void OnAction(const InputEvents::ActionEvent& event) {
                heard.push_back(Format("{} {}", event.action.CStr(), event.value.CStr()));
            }
        };

        class PhysicsSensor3DTest : public PhysicsContactScene3DTest {
        protected:
            float HeightOf(StringView node) const {
                return Require(Node(node).FindTransform()).GetPosition().y;
            }

            const JPH::Body* FindJoltBody(StringView node) const {
                const JPH::BodyID id = Physics3D().GetState().bodies.Get(Component<RigidBodyComponent>(node)).body;
                return id.IsInvalid() ? nullptr : JoltSystem().GetBodyLockInterfaceNoLock().TryGetBody(id);
            }

            float MassOf(StringView node) const {
                const JPH::Body* const body = FindJoltBody(node);
                return body != nullptr ? 1.0f / body->GetMotionProperties()->GetInverseMass() : 0.0f;
            }

            /// "Sensor>Visitor" of each contact of @p kind, in the order of the array
            Vector<String> Names(PhysicsContactKind kind) const {
                Vector<String> names;
                for (const PhysicsContact& contact : Contacts(kind)) {
                    names.push_back(Format("{}>{}", NameOf(contact.a).c_str(), NameOf(contact.b).c_str()));
                }
                return names;
            }

            /// Both sensor kinds of the last step as lines: equal text is equal arrays
            String Dump() const {
                String lines;
                for (const PhysicsContactKind kind : {PhysicsContactKind::SensorEnd, PhysicsContactKind::SensorBegin}) {
                    for (const String& name : Names(kind)) {
                        lines += Format("{} {}\n", EnumUtils<PhysicsContactKind>::ToString(kind).data(), name.c_str());
                    }
                }
                return lines;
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

    TEST_F(PhysicsSensor3DTest, ASensorSeesABallThatFallsThroughItEnterAndLeaveAndIsTheFirstSide) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, ContactFloor3D(), Zone("Zone", 3.0f), ContactBall3D("Ball", 0.0f, 6.0f))));

        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::SensorBegin));
        const PhysicsContact begin = Only(PhysicsContactKind::SensorBegin, "Zone", "Ball");
        EXPECT_TRUE(begin.a.sensor);
        EXPECT_FALSE(begin.b.sensor);
        EXPECT_EQ(String(begin.a.bodyNode->GetName().CStr()), "Zone");
        EXPECT_NEAR(HeightOf("Ball"), 4.0f, 0.2f) << "in when its bottom meets the top of the sensor";
        EXPECT_TRUE(Contacts(PhysicsContactKind::SensorEnd).empty());

        Step();
        EXPECT_TRUE(Contacts(PhysicsContactKind::SensorBegin).empty()) << "a ball in the sensor is no news";

        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::SensorEnd));
        const PhysicsContact end = Only(PhysicsContactKind::SensorEnd, "Zone", "Ball");
        EXPECT_TRUE(end.a.sensor);
        EXPECT_NEAR(HeightOf("Ball"), 2.0f, 0.2f);
        EXPECT_TRUE(Contacts(PhysicsContactKind::BeginTouch).empty()) << "a sensor is no touch";
    }

    TEST_F(PhysicsSensor3DTest, AStaticVisitorAndASleepingOneAreSeen) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, ContactFloor3D(), Zone("StaticZone", 3.0f), Marker("Statue", 0.0f, 3.0f))));
        Step();
        Only(PhysicsContactKind::SensorBegin, "StaticZone", "Statue");

        Insert(ContactBall3D("Sleeper", 5.0f, 0.5f));
        Step(3 * kStepsPerSecond);
        ASSERT_NE(FindJoltBody("Sleeper"), nullptr);
        ASSERT_FALSE(FindJoltBody("Sleeper")->IsActive()) << "the ball rests, so Jolt put it to sleep";

        // Over the ball and clear of the floor it rests on
        Insert(R"(<node name="LowZone"><components><component type="TransformComponent" x="5" y="0.8"/><component type="RigidBodyComponent" bodyType="Static"/>
            <component type="BoxColliderComponent" sensor="true"><size x="0.5" y="0.4" z="0.5"/></component></components></node>)");
        Step();
        Only(PhysicsContactKind::SensorBegin, "LowZone", "Sleeper");
    }

    TEST_F(PhysicsSensor3DTest, ASensorAddsNoMassAndPushesNothing) {
        constexpr StringView kRadar = R"(<children><node name="Radar"><components><component type="TransformComponent"/>
            <component type="SphereColliderComponent" radius="3" sensor="true"/></components></node></children>)";
        const String sensed = Format(R"(<node name="Sensed"><components><component type="TransformComponent" x="5" y="3"/><component type="RigidBodyComponent"/>
            <component type="BoxColliderComponent"><size x="1" y="1" z="1"/></component></components>{}</node>)",
                                     kRadar);
        const String plain = R"(<node name="Plain"><components><component type="TransformComponent" x="-5" y="3"/><component type="RigidBodyComponent"/>
            <component type="BoxColliderComponent"><size x="1" y="1" z="1"/></component></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}", kWorld3D, ContactFloor3D(), plain, sensed, ContactBall3D("Bystander", 7.0f, 0.5f))));
        Step();
        EXPECT_NEAR(MassOf("Sensed"), MassOf("Plain"), 1.0e-4f);
        EXPECT_GT(MassOf("Plain"), 0.0f);

        Step(3 * kStepsPerSecond);
        EXPECT_NEAR(HeightOf("Sensed"), HeightOf("Plain"), 1.0e-3f);
        EXPECT_NEAR(HeightOf("Sensed"), 0.5f, kRest);
        EXPECT_NEAR(Require(Node("Bystander").FindTransform()).GetPosition().x, 7.0f, 1.0e-3f) << "inside the sensor and not pushed by it";
    }

    TEST_F(PhysicsSensor3DTest, ASensorOnADynamicBodyFollowsItAndSeesWhatItPasses) {
        const String rider = R"(<node name="Rider"><components><component type="TransformComponent" y="6"/><component type="RigidBodyComponent"/>
            <component type="BoxColliderComponent"><size x="1" y="1" z="1"/></component></components><children><node name="Radar"><components><component type="TransformComponent"/>
            <component type="SphereColliderComponent" radius="1" sensor="true"/></components></node></children></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, rider, Marker("Marker", 1.2f, 2.0f))));

        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::SensorBegin));
        Only(PhysicsContactKind::SensorBegin, "Radar", "Marker");
        // The sensor of radius 1 meets the marker of radius 0.5, 1.2 metres to the side, 0.9 metres above and below it; the box of the rider passes beside it
        EXPECT_NEAR(HeightOf("Rider"), 2.9f, 0.2f);
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::SensorEnd));
        Only(PhysicsContactKind::SensorEnd, "Radar", "Marker");
        EXPECT_NEAR(HeightOf("Rider"), 1.1f, 0.2f);
    }

    TEST_F(PhysicsSensor3DTest, ABodyWithOnlyASensorIsMadeAndAKinematicOneIsMovedByItsVelocity) {
        const String mover = R"(<node name="Mover"><components><component type="TransformComponent" x="-3" y="1"/><component type="RigidBodyComponent" bodyType="Kinematic">
            <linearVelocity x="2" y="0" z="0"/></component><component type="SphereColliderComponent" radius="0.5" sensor="true"/></components></node>)";
        const String drifter = R"(<node name="Drifter"><components><component type="TransformComponent" x="0" y="8"/><component type="RigidBodyComponent"/>
            <component type="SphereColliderComponent" radius="0.5" sensor="true"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, mover, drifter, Marker("Wall", 0.0f, 1.0f))));
        Step(kStepsPerSecond / 2);

        EXPECT_NE(FindJoltBody("Mover"), nullptr);
        EXPECT_EQ(JoltSystem().GetNumBodies(), 3u);
        EXPECT_NEAR(Require(Node("Mover").FindTransform()).GetPosition().x, -2.0f, 0.05f);
        EXPECT_EQ(HeightOf("Drifter"), 8.0f) << "a body that has only a sensor has no mass to be pulled by gravity";

        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::SensorBegin));
        Only(PhysicsContactKind::SensorBegin, "Mover", "Wall");
        EXPECT_NEAR(Require(Node("Mover").FindTransform()).GetPosition().x, -1.0f, 0.1f);
    }

    TEST_F(PhysicsSensor3DTest, AStaticBodyWithOnlyASensorTakesPart) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, Zone("Zone", 3.0f))));
        Step();

        ASSERT_NE(FindJoltBody("Zone"), nullptr);
        EXPECT_EQ(JoltSystem().GetNumBodies(), 1u);
    }

    TEST_F(PhysicsSensor3DTest, TheLayersAndMasksOfASensorAndOfWhatEntersItBothHold) {
        const String zone = Zone("Zone", 0.0f, R"(collisionLayer="Red")", MaskOf("Red"));
        const String seen = Marker("Seen", -1.0f, 0.0f, R"(collisionLayer="Red")");
        const String plain = Marker("Plain", 0.0f, 0.0f);
        const String shy = Marker("Shy", 1.0f, 0.0f, R"(collisionLayer="Red")", MaskOf("Blue"));
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}", kWorld3D, zone, seen, plain, shy)));
        Step();

        EXPECT_EQ(Names(PhysicsContactKind::SensorBegin), (Vector<String>{"Zone>Seen"}));
    }

    TEST_F(PhysicsSensor3DTest, ARemovedSensorEndsWhatWasInIt) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, Zone("Zone", 0.0f), Marker("Inside", 0.0f, 0.0f))));
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::SensorBegin, 2));
        Main().GetRootNode().RemoveChild(&Node("Zone"));
        Step();
        Only(PhysicsContactKind::SensorEnd, "Zone", "Inside");
        Step();
        EXPECT_TRUE(Contacts(PhysicsContactKind::SensorEnd).empty());
    }

    TEST_F(PhysicsSensor3DTest, ARemovedVisitorEndsUnderItsOwnNameThoughAnotherTookItsPlace) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, Zone("Zone", 0.0f), Marker("Inside", 0.0f, 0.0f))));
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::SensorBegin, 2));
        Main().GetRootNode().RemoveChild(&Node("Inside"));
        Insert(Marker("Newcomer", 0.0f, 0.0f));
        Step();

        Only(PhysicsContactKind::SensorEnd, "Zone", "Inside");
        Only(PhysicsContactKind::SensorBegin, "Zone", "Newcomer");
    }

    TEST_F(PhysicsSensor3DTest, ADisabledOwnerAndADisabledSensorEndWhatWasInItAndComeBackWithIt) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, Zone("Zone", 0.0f), Marker("Inside", 0.0f, 0.0f))));
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::SensorBegin, 2));

        Component<RigidBodyComponent>("Zone").SetEnabled(false);
        Step();
        Only(PhysicsContactKind::SensorEnd, "Zone", "Inside");
        Component<RigidBodyComponent>("Zone").SetEnabled(true);
        Step();
        Only(PhysicsContactKind::SensorBegin, "Zone", "Inside");

        Component<BoxColliderComponent>("Zone").SetEnabled(false);
        Step();
        Only(PhysicsContactKind::SensorEnd, "Zone", "Inside");
        Component<BoxColliderComponent>("Zone").SetEnabled(true);
        Step();
        Only(PhysicsContactKind::SensorBegin, "Zone", "Inside");
    }

    TEST_F(PhysicsSensor3DTest, ADroppedWorldReportsNoEndAndTheNewOneBeginsAgain) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, Zone("Zone", 0.0f), Marker("Inside", 0.0f, 0.0f))));
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::SensorBegin, 2));

        Component<PhysicsWorld3DComponent>("World3D").SetUnitsPerMeter(2.0f);
        ASSERT_FALSE(Physics3D().IsBuilt());
        EXPECT_TRUE(Contacts(PhysicsContactKind::SensorBegin).empty());
        Step();
        EXPECT_TRUE(Contacts(PhysicsContactKind::SensorEnd).empty()) << "the new world has no memory of the old one";
        EXPECT_EQ(Names(PhysicsContactKind::SensorBegin), (Vector<String>{"Zone>Inside"}));
    }

    TEST_F(PhysicsSensor3DTest, ASensorThatIsMadeSmallerEndsOnlyWhatLeftIt) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, Zone("Zone", 0.0f), Marker("Near", 0.0f, 0.0f), Marker("Far", 1.5f, 0.0f))));
        Step();
        EXPECT_EQ(Names(PhysicsContactKind::SensorBegin), (Vector<String>{"Zone>Near", "Zone>Far"}));

        Component<BoxColliderComponent>("Zone").SetSize({1.0f, 1.0f, 1.0f});
        Step();
        EXPECT_EQ(Names(PhysicsContactKind::SensorEnd), (Vector<String>{"Zone>Far"}));
        EXPECT_TRUE(Contacts(PhysicsContactKind::SensorBegin).empty());
    }

    TEST_F(PhysicsSensor3DTest, AnEnterAndAnExitActionAreSentByASensorAndByWhatEntersIt) {
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}", kWorld3D, Zone("Zone", 3.0f, R"(enterAction="In" exitAction="Out")"), ContactBall3D("Ball", 0.0f, 6.0f, R"(enterAction="Seen" exitAction="Left")"))));

        EXPECT_EQ(StepToAction(), (Vector<String>{"In Ball", "Seen Zone"}));
        Step(3);
        EXPECT_TRUE(_actions.heard.empty()) << "nothing while the ball is inside";
        EXPECT_EQ(StepToAction(), (Vector<String>{"Out Ball", "Left Zone"}));
    }

    TEST_F(PhysicsSensor3DTest, TwoSensorsDoNotSeeEachOtherAndEachSeesWhatIsInIt) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, Zone("Left", 0.0f), Zone("Right", 0.0f), Marker("Inside", 0.0f, 0.0f))));
        Step();

        EXPECT_EQ(Names(PhysicsContactKind::SensorBegin), (Vector<String>{"Left>Inside", "Right>Inside"}));
    }

    TEST_F(PhysicsSensor3DTest, TheArraysOfASensorOverAPileOfBallsAreEqualEntryByEntryWithOneThreadAndWithFour) {
        String nodes = Format("{}{}{}", kWorld3D, ContactFloor3D(), Zone("Zone", 3.0f));
        for (int i = 0; i < 12; ++i) {
            nodes += ContactBall3D(Format("Ball{}", i), 0.4f * static_cast<float>(i % 3), 2.0f + 1.1f * static_cast<float>(i));
        }
        const auto run = [&](uint32_t threads) {
            Load(nodes);
            Physics3D().SetThreadCount(threads);
            String log;
            for (int i = 0; i < 4 * kStepsPerSecond; ++i) {
                Step();
                log += Dump();
            }
            return log;
        };
        const String single = run(1);
        EXPECT_NE(single.find("SensorBegin"), String::npos);
        EXPECT_NE(single.find("SensorEnd"), String::npos);
#if !BE_SINGLE_THREAD
        const String again = run(1);
        EXPECT_EQ(again, single);
        const String pooled = run(4);
        EXPECT_GT(Physics3D().GetThreadCount(), 1u);
        EXPECT_EQ(pooled, single);
#endif
    }

}  // namespace BECore::Tests
