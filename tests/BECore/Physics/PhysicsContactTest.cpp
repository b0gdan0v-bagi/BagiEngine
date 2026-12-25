// What a step of a physics scene saw of contacts: the arrays of the world, who they name, and the event sent to reporting colliders

#include <BECore/Physics/PhysicsSceneTestSupport.h>
#include <Common/Printers.h>
#include <Physics/Components/Chain2DColliderComponent.h>
#include <Physics/Components/PhysicsWorld2DComponent.h>
#include <Physics/Components/SphereColliderComponent.h>

namespace BECore::Tests {

    namespace {

        /// A static sensor across the way of a ball that falls to the floor, from y = 200 to 240
        constexpr StringView kZone = R"(<node name="Zone"><components><component type="TransformComponent" x="300" y="200"/><component type="RectComponent" width="200" height="40"/>
            <component type="RigidBodyComponent" bodyType="Static"/><component type="BoxColliderComponent" sensor="true"/></components></node>)";

        /// The top of kBall at rest on the floor
        constexpr float kOnFloor = 360.0f;

        constexpr StringView kReporting = R"(<component type="SphereColliderComponent" reportContacts="true"/>)";

        constexpr StringView kReportingFloor = R"(<node name="Floor"><components><component type="TransformComponent" x="0" y="400"/><component type="RectComponent" width="800" height="40"/>
            <component type="RigidBodyComponent" bodyType="Static"/><component type="BoxColliderComponent" reportContacts="true"/></components></node>)";

        /// A static sensor that reports, with the corner of its box at (@p x, 200)
        String ReportingZone(StringView name, float x) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="200"/><component type="RectComponent" width="200" height="40"/>
                <component type="RigidBodyComponent" bodyType="Static"/><component type="BoxColliderComponent" sensor="true" reportContacts="true"/></components></node>)",
                          name, x);
        }

        /// Keeps what the events said, as "kind self>other"; `react` runs inside the handler, after that
        class ContactListener : public SubscriptionHolder {
        public:
            ContactListener() {
                Subscribe<PhysicsContactEvent, &ContactListener::OnContact>(this);
            }

            /// The events heard since the last call, sorted
            Vector<String> Take() {
                Vector<String> taken = eastl::move(heard);
                heard.clear();
                eastl::sort(taken.begin(), taken.end());
                return taken;
            }

            Vector<String> heard;
            MoveOnlyFunction<void(const PhysicsContactEvent&)> react;

        private:
            void OnContact(const PhysicsContactEvent& event) {
                heard.push_back(Format("{} {}>{}", EnumUtils<PhysicsContactKind>::ToString(event.kind), event.self.node->GetName().CStr(), event.other.node->GetName().CStr()));
                if (react) {
                    react(event);
                }
            }
        };

        class PhysicsContactTest : public PhysicsSceneTest {
        protected:
            Span<const PhysicsContact> Contacts(PhysicsContactKind kind) const {
                return Physics().GetContacts(kind);
            }

            /// Steps until the world has a contact of @p kind
            void StepUntil(PhysicsContactKind kind, int most = kSettleSteps) {
                for (int i = 0; i < most; ++i) {
                    Step();
                    if (!Contacts(kind).empty()) {
                        return;
                    }
                }
                FAIL() << "no contact of the kind " << EnumUtils<PhysicsContactKind>::ToString(kind).data() << " in " << most << " steps";
            }

            static String NameOf(const PhysicsContactSide& side) {
                return side.node ? String(side.node->GetName().CStr()) : String();
            }

            /// The one contact of @p kind, its sides named @p first and @p second whichever way round
            PhysicsContact Only(PhysicsContactKind kind, StringView first, StringView second) const {
                const Span<const PhysicsContact> contacts = Contacts(kind);
                EXPECT_EQ(contacts.size(), 1u);
                if (contacts.empty()) {
                    return {};
                }
                PhysicsContact contact = contacts[0];
                if (NameOf(contact.a) != first) {
                    eastl::swap(contact.a, contact.b);
                    contact.normal = {-contact.normal.x, -contact.normal.y, -contact.normal.z};
                }
                EXPECT_EQ(NameOf(contact.a), first);
                EXPECT_EQ(NameOf(contact.b), second);
                return contact;
            }
        };

    }  // namespace

    TEST_F(PhysicsContactTest, ATouchBeginsWithItsPlaceAndEndsWhenTheShapesPart) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, kFloor, kBall)));
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::BeginTouch));
        const PhysicsContact begin = Only(PhysicsContactKind::BeginTouch, "Ball", "Floor");
        EXPECT_EQ(begin.a.bodyNode.Get(), &Node("Ball"));
        EXPECT_EQ(begin.a.collider.Get(), &Component<SphereColliderComponent>("Ball"));
        EXPECT_NEAR(begin.point.x, 400.0f, kRestTolerance);
        EXPECT_NEAR(begin.point.y, 400.0f, 2.0f * kRestTolerance);
        EXPECT_NEAR(begin.normal.y, 1.0f, 1.0e-3f);

        Step(kStepsPerSecond);
        EXPECT_TRUE(Contacts(PhysicsContactKind::BeginTouch).empty()) << "a touch begins once";

        Require(Node("Ball").FindTransform()).SetPosition2D({380.0f, 100.0f});
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::EndTouch, 2));
        const PhysicsContact end = Only(PhysicsContactKind::EndTouch, "Ball", "Floor");
        EXPECT_EQ(end.point.y, 0.0f);
        EXPECT_EQ(end.normal.y, 0.0f);
    }

    TEST_F(PhysicsContactTest, ASensorSeesWhatEntersAndLeavesItAndIsTheFirstSide) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld, kFloor, kZone, kBall)));
        for (const PhysicsContactKind kind : {PhysicsContactKind::SensorBegin, PhysicsContactKind::SensorEnd}) {
            ASSERT_NO_FATAL_FAILURE(StepUntil(kind));
            ASSERT_EQ(Contacts(kind).size(), 1u);
            EXPECT_EQ(NameOf(Contacts(kind)[0].a), "Zone");
            EXPECT_TRUE(Contacts(kind)[0].a.sensor);
            EXPECT_EQ(NameOf(Contacts(kind)[0].b), "Ball");
            EXPECT_FALSE(Contacts(kind)[0].b.sensor);
        }
    }

    TEST_F(PhysicsContactTest, OnlyAMeetingFasterThanTheThresholdIsAHit) {
        // The ball of kBall falls 260 units and lands at about 700 per second; the low one falls 2 units
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld, kFloor, kBall, BallNode("Low", 100.0f, kOnFloor - 2.0f))));
        Vector<String> hit;
        float speed = 0.0f;
        for (int i = 0; i < 2 * kStepsPerSecond; ++i) {
            Step();
            for (const PhysicsContact& contact : Contacts(PhysicsContactKind::Hit)) {
                const bool aIsFloor = NameOf(contact.a) == "Floor";
                hit.push_back(NameOf(aIsFloor ? contact.b : contact.a));
                speed = contact.approachSpeed;
                EXPECT_NEAR(contact.point.y, 400.0f, 10.0f);
                EXPECT_NEAR(contact.normal.y, aIsFloor ? -1.0f : 1.0f, 1.0e-3f);
            }
        }
        ASSERT_EQ(hit.size(), 1u);
        EXPECT_EQ(hit[0], "Ball");
        EXPECT_GT(speed, 600.0f);
        EXPECT_LT(speed, 800.0f);
    }

    TEST_F(PhysicsContactTest, AWriteOfTheThresholdReachesTheLiveWorld) {
        constexpr StringView kDeafWorld = R"(<node name="World"><components><component type="PhysicsWorld2DComponent" hitSpeedThreshold="2000"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kDeafWorld, kFloor, kBall)));
        Step();
        const b2WorldId built = World();
        Component<PhysicsWorld2DComponent>("World").SetHitSpeedThreshold(100.0f);
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::Hit));
        EXPECT_EQ(b2StoreWorldId(World()), b2StoreWorldId(built));

        Require(Node("Ball").FindTransform()).SetPosition2D({380.0f, 100.0f});
        Component<RigidBodyComponent>("Ball").SetLinearVelocity({0.0f, 0.0f, 0.0f});
        Component<PhysicsWorld2DComponent>("World").SetHitSpeedThreshold(2000.0f);
        for (int i = 0; i < 2 * kStepsPerSecond; ++i) {
            Step();
            EXPECT_TRUE(Contacts(PhysicsContactKind::Hit).empty());
        }
    }

    TEST_F(PhysicsContactTest, ARemovedBodyEndsItsTouchUnderItsOwnNameThoughANewShapeTookItsPlace) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, kFloor, BallNode("Old", 380.0f, kOnFloor))));
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::BeginTouch));
        const IntrusivePtr<SceneNode> old(&Node("Old"));
        const IntrusivePtr<ColliderComponent> collider(&Component<SphereColliderComponent>("Old"));
        const int32_t slot = Physics().GetState().colliders.Get(*collider).shape.index1;

        Main().GetRootNode().RemoveChild(old.Get());
        Insert(BallNode("New", 100.0f, kOnFloor));
        Step();

        ASSERT_EQ(Physics().GetState().colliders.Get(Component<SphereColliderComponent>("New")).shape.index1, slot) << "the case needs Box2D to use the slot again";
        const PhysicsContact end = Only(PhysicsContactKind::EndTouch, "Old", "Floor");
        EXPECT_EQ(end.a.node.Get(), old.Get());
        EXPECT_EQ(end.a.bodyNode.Get(), old.Get());
        EXPECT_EQ(end.a.collider.Get(), collider.Get());
        Only(PhysicsContactKind::BeginTouch, "New", "Floor");

        Step();
        EXPECT_TRUE(Contacts(PhysicsContactKind::EndTouch).empty());
    }

    TEST_F(PhysicsContactTest, ARemovedSensorEndsWhatWasInIt) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, kZone, BallNode("Inside", 380.0f, 200.0f, R"(bodyType="Static")"))));
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::SensorBegin, 2));
        Main().GetRootNode().RemoveChild(&Node("Zone"));
        Step();
        Only(PhysicsContactKind::SensorEnd, "Zone", "Inside");
    }

    TEST_F(PhysicsContactTest, AChainReportsItsTouchesAndARemadeShapeEndsAndBeginsThem) {
        constexpr StringView kGround = R"(<node name="Ground"><components><component type="TransformComponent" x="380" y="380"/><component type="RectComponent" width="40" height="40"/>
            <component type="RigidBodyComponent" bodyType="Static"/><component type="Chain2DColliderComponent"><points><item x="-300" y="0"/><item x="300" y="0"/></points></component></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, kGround, kBall)));
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::BeginTouch));
        Only(PhysicsContactKind::BeginTouch, "Ball", "Ground");
        Step(kStepsPerSecond);

        // A chain and a single shape are destroyed by different calls of Box2D
        for (ColliderComponent* const remade :
             {static_cast<ColliderComponent*>(&Component<Chain2DColliderComponent>("Ground")), static_cast<ColliderComponent*>(&Component<SphereColliderComponent>("Ball"))}) {
            remade->OnPropertyWritten("friction");
            Step();
            Only(PhysicsContactKind::EndTouch, "Ball", "Ground");
            Only(PhysicsContactKind::BeginTouch, "Ball", "Ground");
        }
    }

    TEST_F(PhysicsContactTest, APausedWorldKeepsItsContactsAndADroppedOneHasNone) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, kFloor, kBall)));
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::BeginTouch));
        const uint64_t steps = Physics().GetStepCount();

        Component<PhysicsWorld2DComponent>("World").SetEnabled(false);
        Step(3);
        EXPECT_EQ(Physics().GetStepCount(), steps);
        EXPECT_EQ(Contacts(PhysicsContactKind::BeginTouch).size(), 1u);

        Component<PhysicsWorld2DComponent>("World").SetUnitsPerMeter(50.0f);
        ASSERT_FALSE(Physics().IsBuilt());
        EXPECT_EQ(Physics().GetStepCount(), steps);
        EXPECT_TRUE(Contacts(PhysicsContactKind::BeginTouch).empty());
    }

    TEST_F(PhysicsContactTest, OnlyAReportingColliderIsToldAndTheNormalPointsAwayFromIt) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld, kReportingFloor, BallNode("Told", 380.0f, kOnFloor, {}, kReporting), BallNode("Silent", 100.0f, kOnFloor))));
        ContactListener listener;
        Vector<float> normals;
        listener.react = [&normals](const PhysicsContactEvent& event) {
            if (event.other.node->GetName() != "Silent"_intern && event.self.node->GetName() != "Silent"_intern) {
                normals.push_back(event.self.node->GetName() == "Told"_intern ? event.normal.y : -event.normal.y);
            }
        };
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::BeginTouch, 3));
        EXPECT_EQ(listener.Take(), (Vector<String>{"BeginTouch Floor>Silent", "BeginTouch Floor>Told", "BeginTouch Told>Floor"}));
        ASSERT_EQ(normals.size(), 2u);
        EXPECT_NEAR(normals[0], 1.0f, 1.0e-3f);
        EXPECT_NEAR(normals[1], 1.0f, 1.0e-3f);

        // The flag is no part of the shape
        Component<SphereColliderComponent>("Told").OnPropertyWritten("reportContacts");
        Step();
        EXPECT_TRUE(listener.Take().empty());

        // A shape made anew is out and in again, in this order
        Component<SphereColliderComponent>("Silent").OnPropertyWritten("friction");
        Step();
        ASSERT_EQ(listener.heard.size(), 2u);
        EXPECT_EQ(listener.heard[0], "EndTouch Floor>Silent");
        EXPECT_EQ(listener.heard[1], "BeginTouch Floor>Silent");
    }

    TEST_F(PhysicsContactTest, ADisabledColliderIsNotToldOfTheEndItMakes) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, kReportingFloor, BallNode("Ball", 380.0f, kOnFloor, {}, kReporting))));
        ContactListener listener;
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::BeginTouch, 3));
        listener.Take();
        Component<SphereColliderComponent>("Ball").SetEnabled(false);
        Step();
        EXPECT_EQ(listener.Take(), (Vector<String>{"EndTouch Floor>Ball"}));
    }

    TEST_F(PhysicsContactTest, ASensorAndWhatEntersItAreEachToldOnceThoughBothAreSensors) {
        const String inside = BallNode("Inside", 380.0f, 200.0f, R"(bodyType="Static")", kReporting);
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld, ReportingZone("Left", 200.0f), ReportingZone("Right", 390.0f), inside)));
        ContactListener listener;
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::SensorBegin, 2));
        // Box2D lets each of two sensors see the other: two entries of the array for that pair
        EXPECT_EQ(Contacts(PhysicsContactKind::SensorBegin).size(), 4u);
        EXPECT_EQ(listener.Take(),
                  (Vector<String>{"SensorBegin Inside>Left", "SensorBegin Inside>Right", "SensorBegin Left>Inside", "SensorBegin Left>Right", "SensorBegin Right>Inside", "SensorBegin Right>Left"}));

        Require(Node("Right").FindTransform()).SetPosition2D({600.0f, 200.0f});
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::SensorEnd, 2));
        EXPECT_EQ(listener.Take(), (Vector<String>{"SensorEnd Inside>Right", "SensorEnd Left>Right", "SensorEnd Right>Inside", "SensorEnd Right>Left"}));
    }

    TEST_F(PhysicsContactTest, AHandlerMayRemoveTheOtherBodyWhoseEndThenComesWithTheNextStep) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, ReportingZone("Zone", 300.0f), BallNode("Ball", 380.0f, 200.0f, R"(bodyType="Static")", kReporting))));
        ContactListener listener;
        bool outOfTree = false;
        listener.react = [this, &outOfTree](const PhysicsContactEvent& event) {
            if (event.kind == PhysicsContactKind::SensorBegin && event.self.node->GetName() == "Zone"_intern) {
                Main().GetRootNode().RemoveChild(event.other.node.Get());
            } else if (event.kind == PhysicsContactKind::SensorEnd) {
                outOfTree = event.other.node->TryGetScene() == nullptr;
            }
        };
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::SensorBegin, 2));
        EXPECT_EQ(listener.Take(), (Vector<String>{"SensorBegin Zone>Ball"})) << "the removed ball is not told";
        Step();
        EXPECT_EQ(listener.Take(), (Vector<String>{"SensorEnd Zone>Ball"}));
        EXPECT_TRUE(outOfTree);
    }

    TEST_F(PhysicsContactTest, AHandlerThatRemovesItsNodeOrTheWorldHearsNoMore) {
        const String zones = Format("{}{}", ReportingZone("Left", 200.0f), ReportingZone("Right", 390.0f));
        const String ball = BallNode("Ball", 380.0f, 200.0f, R"(bodyType="Static")", kReporting);
        ContactListener listener;

        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, zones, ball)));
        listener.react = [this](const PhysicsContactEvent& event) {
            if (event.self.node->GetName() == "Ball"_intern) {
                Main().GetRootNode().RemoveChild(event.self.node.Get());
            }
        };
        Step();
        const Vector<String> heard = listener.Take();
        EXPECT_EQ(eastl::count_if(heard.begin(), heard.end(), [](const String& line) { return line.find("Ball>") != String::npos; }), 1);
        EXPECT_GT(heard.size(), 1u) << "the others are still told";

        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, zones, ball)));
        listener.react = [this](const PhysicsContactEvent&) { Main().GetRootNode().RemoveChild(&Node("World")); };
        Step();
        EXPECT_EQ(listener.Take().size(), 1u);
        EXPECT_FALSE(Physics().IsBuilt());
    }

}  // namespace BECore::Tests
