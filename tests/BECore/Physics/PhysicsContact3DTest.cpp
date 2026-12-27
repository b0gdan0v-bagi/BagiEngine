// What a step of a 3D physics scene saw of the touches of solid shapes: the arrays of the world, and who they name

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>
// clang-format on
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <Common/Printers.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/SphereColliderComponent.h>

namespace BECore::Tests {

    namespace {

        constexpr float kRest = 0.05f;  // how far a resting shape may sit from where its sides touch, in metres: Jolt lets shapes overlap by its slop
        constexpr float kPlace = 1.0e-2f;
        constexpr int kSettle3D = 5 * kStepsPerSecond;

        /// A kinematic box of 4 by 1 by 4 metres with no velocity, its top at y = 0: nothing that lands on it wakes it
        constexpr StringView kPlatform = R"(<node name="Platform"><components><component type="TransformComponent" y="-0.5"/>
            <component type="RigidBodyComponent" bodyType="Kinematic"/><component type="BoxColliderComponent"><size x="4" y="1" z="4"/></component></components></node>)";

        /// A box of 1 by 1 by 1 metres at (@p x, @p y, @p z)
        String Crate(StringView name, float x, float y, float z = 0.0f) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}" z="{}"/><component type="RigidBodyComponent"/>
                <component type="BoxColliderComponent"><size x="1" y="1" z="1"/></component></components></node>)",
                          name, x, y, z);
        }

        class PhysicsContact3DTest : public PhysicsContactScene3DTest {
        protected:
            bool IsAsleep(StringView node) const {
                const JPH::BodyID id = Physics3D().GetState().bodies.Get(Component<RigidBodyComponent>(node)).body;
                const JPH::Body* const body = id.IsInvalid() ? nullptr : JoltSystem().GetBodyLockInterfaceNoLock().TryGetBody(id);
                return body != nullptr && !body->IsActive();
            }

            /// Steps @p steps and counts the contacts of @p kind that came
            size_t CountWhileStepping(PhysicsContactKind kind, int steps) {
                size_t count = 0;
                for (int i = 0; i < steps; ++i) {
                    Step();
                    count += Contacts(kind).size();
                }
                return count;
            }
        };

    }  // namespace

    TEST_F(PhysicsContact3DTest, ATouchBeginsWithItsPlaceAndEndsWhenTheShapesPart) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, ContactFloor3D(), ContactBall3D("Ball", 1.0f, 3.0f))));
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::BeginTouch));
        const PhysicsContact begin = Only(PhysicsContactKind::BeginTouch, "Ball", "Floor");
        EXPECT_EQ(begin.a.bodyNode.Get(), &Node("Ball"));
        EXPECT_EQ(begin.a.collider.Get(), &Component<SphereColliderComponent>("Ball"));
        EXPECT_FALSE(begin.a.sensor);
        EXPECT_NEAR(begin.point.x, 1.0f, kRest);
        EXPECT_NEAR(begin.point.y, 0.0f, 2.0f * kRest);
        EXPECT_NEAR(begin.point.z, 0.0f, kRest);
        EXPECT_NEAR(begin.normal.y, -1.0f, kPlace) << "from the ball down to the floor";

        EXPECT_EQ(CountWhileStepping(PhysicsContactKind::BeginTouch, kStepsPerSecond), 0u) << "a touch begins once";
        EXPECT_TRUE(IsAsleep("Ball")) << "the case needs the touch to outlive the sleep of the ball";
        EXPECT_TRUE(Contacts(PhysicsContactKind::EndTouch).empty());

        Require(Node("Ball").FindTransform()).SetPosition({1.0f, 4.0f, 0.0f});
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::EndTouch, 2));
        const PhysicsContact end = Only(PhysicsContactKind::EndTouch, "Ball", "Floor");
        EXPECT_EQ(end.point.y, 0.0f);
        EXPECT_EQ(end.normal.y, 0.0f);
        EXPECT_EQ(end.a.collider.Get(), &Component<SphereColliderComponent>("Ball"));
    }

    TEST_F(PhysicsContact3DTest, OnlyAMeetingFasterThanTheThresholdIsAHit) {
        // The ball that falls 3.5 metres lands at about 8 m/s; the low one falls 2 centimetres
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, ContactFloor3D(), ContactBall3D("Ball", 0.0f, 4.0f), ContactBall3D("Low", 4.0f, 0.52f))));
        Vector<String> hit;
        float speed = 0.0f;
        for (int i = 0; i < 3 * kStepsPerSecond; ++i) {
            Step();
            for (const PhysicsContact& contact : Contacts(PhysicsContactKind::Hit)) {
                const bool aIsFloor = NameOf(contact.a) == "Floor";
                hit.push_back(NameOf(aIsFloor ? contact.b : contact.a));
                speed = contact.approachSpeed;
                EXPECT_NEAR(contact.point.y, 0.0f, 0.1f);
                EXPECT_NEAR(contact.normal.y, aIsFloor ? 1.0f : -1.0f, kPlace);
            }
        }
        ASSERT_EQ(hit.size(), 1u);
        EXPECT_EQ(hit[0], "Ball");
        EXPECT_GT(speed, 7.0f);
        EXPECT_LT(speed, 9.0f);
    }

    TEST_F(PhysicsContact3DTest, AWriteOfTheThresholdReachesTheLiveWorld) {
        constexpr StringView kDeafWorld = R"(<node name="World3D"><components><component type="PhysicsWorld3DComponent" hitSpeedThreshold="100"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kDeafWorld, ContactFloor3D(), ContactBall3D("Ball", 0.0f, 4.0f))));
        Step();
        const JPH::PhysicsSystem* const built = &JoltSystem();
        Component<PhysicsWorld3DComponent>("World3D").SetHitSpeedThreshold(1.0f);
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::Hit));
        EXPECT_EQ(&JoltSystem(), built) << "no new world";

        Require(Node("Ball").FindTransform()).SetPosition({0.0f, 4.0f, 0.0f});
        Component<RigidBodyComponent>("Ball").SetLinearVelocity({});
        Component<PhysicsWorld3DComponent>("World3D").SetHitSpeedThreshold(100.0f);
        EXPECT_EQ(CountWhileStepping(PhysicsContactKind::Hit, 3 * kStepsPerSecond), 0u);
    }

    TEST_F(PhysicsContact3DTest, ARemovedBodyEndsItsTouchUnderItsOwnNameThoughANewBodyTookItsPlace) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, ContactFloor3D(), ContactBall3D("Old", 0.0f, 0.5f))));
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::BeginTouch, 4));
        const IntrusivePtr<SceneNode> old(&Node("Old"));
        const IntrusivePtr<ColliderComponent> collider(&Component<SphereColliderComponent>("Old"));

        Main().GetRootNode().RemoveChild(old.Get());
        Insert(ContactBall3D("New", 0.0f, 0.5f));
        Step();

        const PhysicsContact end = Only(PhysicsContactKind::EndTouch, "Old", "Floor");
        EXPECT_EQ(end.a.node.Get(), old.Get());
        EXPECT_EQ(end.a.bodyNode.Get(), old.Get());
        EXPECT_EQ(end.a.collider.Get(), collider.Get());
        Only(PhysicsContactKind::BeginTouch, "New", "Floor");

        Step();
        EXPECT_TRUE(Contacts(PhysicsContactKind::EndTouch).empty());
    }

    TEST_F(PhysicsContact3DTest, ARemadeShapeEndsAndBeginsItsTouchesInOneStep) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, ContactFloor3D(), ContactBall3D("Ball", 0.0f, 3.0f))));
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::BeginTouch));
        Step(kStepsPerSecond);

        for (ColliderComponent* const remade :
             {static_cast<ColliderComponent*>(&Component<BoxColliderComponent>("Floor")), static_cast<ColliderComponent*>(&Component<SphereColliderComponent>("Ball"))}) {
            remade->OnPropertyWritten("friction");
            Step();
            Only(PhysicsContactKind::EndTouch, "Ball", "Floor");
            Only(PhysicsContactKind::BeginTouch, "Ball", "Floor");
        }
    }

    TEST_F(PhysicsContact3DTest, ADisabledBodyEndsItsTouchesNextStepAndBeginsThemWhenSwitchedOn) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, ContactFloor3D(), ContactBall3D("Ball", 0.0f, 0.5f))));
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::BeginTouch, 4));
        Step(kStepsPerSecond);

        Component<RigidBodyComponent>("Ball").SetEnabled(false);
        Step();
        Only(PhysicsContactKind::EndTouch, "Ball", "Floor");

        Component<RigidBodyComponent>("Ball").SetEnabled(true);
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::BeginTouch, 4));
        Only(PhysicsContactKind::BeginTouch, "Ball", "Floor");
    }

    TEST_F(PhysicsContact3DTest, ASleepingStackKeepsItsTouchesAndEndsThemWhenItIsRemoved) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}", kWorld3D, ContactFloor3D(), Crate("Low", 0.0f, 0.5f), Crate("Middle", 0.0f, 1.5f), Crate("High", 0.0f, 2.5f))));
        size_t begins = 0;
        size_t ends = 0;
        for (int i = 0; i < kSettle3D; ++i) {
            Step();
            begins += Contacts(PhysicsContactKind::BeginTouch).size();
            ends += Contacts(PhysicsContactKind::EndTouch).size();
        }
        ASSERT_TRUE(IsAsleep("High")) << "the case needs a stack that sleeps";
        EXPECT_EQ(begins, 3u) << "the floor and the two joints";
        EXPECT_EQ(ends, 0u) << "Jolt's word that a sleeping pair is lost is not the world's";

        for (const StringView name : {"Low", "Middle", "High"}) {
            Main().GetRootNode().RemoveChild(&Node(name));
        }
        Step();
        EXPECT_EQ(Contacts(PhysicsContactKind::EndTouch).size(), 3u);
        Step();
        EXPECT_TRUE(Contacts(PhysicsContactKind::EndTouch).empty());
    }

    TEST_F(PhysicsContact3DTest, ABallThatLandsOnASleepingKinematicPlatformBeginsAndEndsATouchEachTime) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, kPlatform, ContactBall3D("Ball", 0.0f, 4.0f))));
        for (int landing = 0; landing < 2; ++landing) {
            ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::BeginTouch));
            Only(PhysicsContactKind::BeginTouch, "Ball", "Platform");
            ASSERT_TRUE(IsAsleep("Platform")) << "the case needs a platform that slept before the ball came";

            Component<RigidBodyComponent>("Ball").SetLinearVelocity({0.0f, 5.0f, 0.0f});
            ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::EndTouch));
            Only(PhysicsContactKind::EndTouch, "Ball", "Platform");
        }
    }

    TEST_F(PhysicsContact3DTest, ABallAtRestOnASleepingKinematicPlatformKeepsItsTouchUntilItLeaves) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, kPlatform, ContactBall3D("Ball", 0.0f, 0.5f))));
        size_t begins = 0;
        size_t ends = 0;
        for (int i = 0; i < kSettle3D; ++i) {
            Step();
            begins += Contacts(PhysicsContactKind::BeginTouch).size();
            ends += Contacts(PhysicsContactKind::EndTouch).size();
        }
        ASSERT_TRUE(IsAsleep("Ball") && IsAsleep("Platform")) << "the case needs the touch to outlive the sleep of both";
        EXPECT_EQ(begins, 1u);
        EXPECT_EQ(ends, 0u);

        Component<RigidBodyComponent>("Ball").SetLinearVelocity({0.0f, 5.0f, 0.0f});
        EXPECT_EQ(CountWhileStepping(PhysicsContactKind::EndTouch, kStepsPerSecond / 2), 1u);
    }

    TEST_F(PhysicsContact3DTest, APausedWorldKeepsItsContactsAndADroppedOneHasNoneAndReportsNoEnds) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, ContactFloor3D(), ContactBall3D("Ball", 0.0f, 0.5f))));
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::BeginTouch, 4));
        const uint64_t steps = Physics3D().GetStepCount();

        Component<PhysicsWorld3DComponent>("World3D").SetEnabled(false);
        Step(3);
        EXPECT_EQ(Physics3D().GetStepCount(), steps);
        EXPECT_EQ(Contacts(PhysicsContactKind::BeginTouch).size(), 1u);

        Component<PhysicsWorld3DComponent>("World3D").SetUnitsPerMeter(2.0f);
        ASSERT_FALSE(Physics3D().IsBuilt());
        EXPECT_EQ(Physics3D().GetStepCount(), steps);
        EXPECT_TRUE(Contacts(PhysicsContactKind::BeginTouch).empty());

        Component<PhysicsWorld3DComponent>("World3D").SetEnabled(true);
        Step();
        EXPECT_TRUE(Contacts(PhysicsContactKind::EndTouch).empty()) << "the new world has no memory of the old one";
    }

    TEST_F(PhysicsContact3DTest, ManyBodiesTakenOutBetweenTwoStepsEndEachTouchOnceInTheOrderTheyWent) {
        String nodes = Format("{}{}{}{}", kWorld3D, ContactFloor3D(), Crate("Low", 7.5f, 0.5f), Crate("High", 7.5f, 1.5f));
        for (int i = 0; i < 10; ++i) {
            nodes += ContactBall3D(Format("Ball{}", i), -6.0f + 1.2f * static_cast<float>(i), 0.5f);
        }
        const auto run = [&](uint32_t threads) {
            Load(nodes);
            Physics3D().SetThreadCount(threads);
            Step(kStepsPerSecond);
            EXPECT_EQ(Physics3D().CountTouchingPairs(), 12u);

            const auto disable = [this](StringView name) { Component<RigidBodyComponent>(name).SetEnabled(false); };
            const auto remove = [this](StringView name) { Main().GetRootNode().RemoveChild(&Node(name)); };
            remove("Ball5");
            disable("Ball2");
            remove("High");
            remove("Ball9");
            disable("Ball0");
            remove("Low");
            // Reshaped by the next step, so after the others, in the order of the tree
            Component<SphereColliderComponent>("Ball7").SetRadius(0.55f);
            Component<SphereColliderComponent>("Ball3").SetRadius(0.55f);
            EXPECT_EQ(Physics3D().CountTouchingPairs(), 6u);
            Step();

            String ends;
            for (const PhysicsContact& contact : Contacts(PhysicsContactKind::EndTouch)) {
                const String a = NameOf(contact.a);
                const String b = NameOf(contact.b);
                ends += Format("{}+{} ", eastl::min(a, b).c_str(), eastl::max(a, b).c_str());
            }
            EXPECT_EQ(ends, "Ball5+Floor Ball2+Floor High+Low Ball9+Floor Ball0+Floor Floor+Low Ball3+Floor Ball7+Floor ");
            const String dump = DumpContacts();
            Step();
            EXPECT_TRUE(Contacts(PhysicsContactKind::EndTouch).empty());
            return dump;
        };
        const String single = run(1);
#if !BE_SINGLE_THREAD
        EXPECT_EQ(run(4), single);
#endif
    }

    TEST_F(PhysicsContact3DTest, TheArraysOfAPileOfBoxesAreEqualEntryByEntryWithOneThreadAndWithFour) {
        String nodes = Format("{}{}", kWorld3D, ContactFloor3D());
        for (int i = 0; i < 12; ++i) {
            const float offset = static_cast<float>(i);
            nodes += Crate(Format("Crate{}", i), 0.35f * static_cast<float>(i % 3), 0.6f + 1.05f * offset);
        }
        const auto run = [&](uint32_t threads) {
            Load(nodes);
            Physics3D().SetThreadCount(threads);
            String log;
            for (int i = 0; i < 4 * kStepsPerSecond; ++i) {
                Step();
                log += DumpContacts();
            }
            return log;
        };
        const String single = run(1);
        EXPECT_NE(single.find("BeginTouch"), String::npos);
        EXPECT_NE(single.find("EndTouch"), String::npos) << "the pile shifts as it falls, so pairs come and go";
#if !BE_SINGLE_THREAD
        const String again = run(1);
        EXPECT_EQ(again, single);
        const String pooled = run(4);
        EXPECT_GT(Physics3D().GetThreadCount(), 1u);
        EXPECT_EQ(pooled, single);
#endif
    }

    TEST_F(PhysicsContact3DTest, ATouchBegunAndLostWithinOneWorldStepEndsAtTheNextAndALaterLandingBeginsAgain) {
        // The first collision step of the two finds the floor 1 cm below the ball and turns it round, the second one has lost it
        constexpr StringView kCutWorld = R"(<node name="World3D"><components><component type="PhysicsWorld3DComponent" collisionSteps="2"/></components></node>)";
        constexpr StringView kThrown = R"(<node name="Ball"><components><component type="TransformComponent" y="0.51"/>
            <component type="RigidBodyComponent"><linearVelocity x="0" y="-6" z="0"/></component>
            <component type="SphereColliderComponent" radius="0.5" restitution="1"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kCutWorld, ContactFloor3D(), kThrown)));

        Step();
        Only(PhysicsContactKind::BeginTouch, "Ball", "Floor");
        EXPECT_TRUE(Contacts(PhysicsContactKind::EndTouch).empty()) << "ends are sent before begins, so this one has to wait";
        ASSERT_GT(Require(Node("Ball").FindTransform()).GetPosition().y, 0.53f) << "the case needs a ball that left within the step";

        Step();
        Only(PhysicsContactKind::EndTouch, "Ball", "Floor");
        EXPECT_TRUE(Contacts(PhysicsContactKind::BeginTouch).empty());

        bool inTouch = false;
        size_t begins = 0;
        for (int i = 0; i < 4 * kStepsPerSecond; ++i) {
            Step();
            for (size_t end = 0; end < Contacts(PhysicsContactKind::EndTouch).size(); ++end) {
                ASSERT_TRUE(inTouch) << "an end of no touch";
                inTouch = false;
            }
            for (size_t begin = 0; begin < Contacts(PhysicsContactKind::BeginTouch).size(); ++begin) {
                ASSERT_FALSE(inTouch) << "a touch that did not end";
                inTouch = true;
                ++begins;
            }
        }
        EXPECT_GE(begins, 2u) << "the ball bounces on";
    }

    TEST_F(PhysicsContact3DTest, ATouchBegunAndLostInOneStepAfterAnotherEndsThatOneAndBeginsAgain) {
        // A ball with 4 cm to spare between the floor and a roof: each world step meets the floor and leaves it again
        constexpr StringView kCutWorld = R"(<node name="World3D"><components><component type="PhysicsWorld3DComponent" collisionSteps="2"><gravity x="0" y="0" z="0"/>
            </component></components></node>)";
        constexpr StringView kThrown = R"(<node name="Ball"><components><component type="TransformComponent" y="0.51"/>
            <component type="RigidBodyComponent"><linearVelocity x="0" y="-6" z="0"/></component>
            <component type="SphereColliderComponent" radius="0.5" restitution="1"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kCutWorld, ContactFloor3D(), StaticBox3D("Roof", {0.0f, 1.54f, 0.0f}, {20.0f, 1.0f, 20.0f}), kThrown)));
        const auto ofTheFloor = [this](PhysicsContactKind kind) {
            size_t count = 0;
            for (const PhysicsContact& contact : Contacts(kind)) {
                count += NameOf(contact.a) == "Floor" || NameOf(contact.b) == "Floor" ? 1 : 0;
            }
            return count;
        };

        Step();
        ASSERT_EQ(ofTheFloor(PhysicsContactKind::BeginTouch), 1u);
        for (int i = 0; i < 4; ++i) {
            Step();
            EXPECT_EQ(ofTheFloor(PhysicsContactKind::EndTouch), 1u);
            EXPECT_EQ(ofTheFloor(PhysicsContactKind::BeginTouch), 1u);
        }
    }

    TEST_F(PhysicsContact3DTest, AHitOfAWorldStepCutInTwoIsThatOfItsFirstCollisionStepWithAnyNumberOfThreads) {
        // Enough pairs that a sort which reorders equal records would show it
        constexpr int kCrates = 40;
        constexpr int kRow = 8;
        constexpr float kSpeed = 6.0f;
        String nodes = Format(R"(<node name="World3D"><components><component type="PhysicsWorld3DComponent" collisionSteps="2" hitSpeedThreshold="0"/></components></node>{})", ContactFloor3D());
        for (int i = 0; i < kCrates; ++i) {
            nodes += Crate(Format("Crate{}", i), 2.0f * static_cast<float>(i % kRow) - 8.0f, 0.5f, 2.0f * static_cast<float>(i / kRow) - 4.0f);
        }
        const auto run = [&](uint32_t threads) {
            Load(nodes);
            Physics3D().SetThreadCount(threads);
            Step(2);
            HashMap<String, float> before;
            for (int i = 0; i < kCrates; ++i) {
                const String name = Format("Crate{}", i);
                Component<RigidBodyComponent>(name).SetLinearVelocity({kSpeed, 0.0f, 0.0f});
                before[name] = Require(Node(name).FindTransform()).GetPosition().x;
            }
            Step();
            EXPECT_EQ(Contacts(PhysicsContactKind::Hit).size(), static_cast<size_t>(kCrates)) << "the case needs every crate pressed on the floor";
            for (const PhysicsContact& contact : Contacts(PhysicsContactKind::Hit)) {
                const String crate = NameOf(contact.a) == "Floor" ? NameOf(contact.b) : NameOf(contact.a);
                // In the second collision step the crate is half a world step farther
                EXPECT_NEAR(contact.point.x, before[crate], kPlace) << crate.c_str();
            }
            return DumpContacts();
        };
        const String single = run(1);
#if !BE_SINGLE_THREAD
        const String pooled = run(8);
        EXPECT_GT(Physics3D().GetThreadCount(), 1u);
        EXPECT_EQ(pooled, single);
#endif
    }

}  // namespace BECore::Tests
