// The physics world of a scene: when its Box2D world lives, what a step does to the transforms, and what the components keep in a file.

#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneStateSnapshot.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Time/Time.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Physics/Box2dRuntime.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/PhysicsWorld2DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/SphereColliderComponent.h>
#include <Physics/Internal/PhysicsLayers.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <Physics/PhysicsWorld2D.h>
#include <TaskSystem/TaskManager.h>
#include <box2d/box2d.h>
#include <gtest/gtest.h>
#include <pugixml.hpp>

namespace BECore::Tests {

    namespace {

        constexpr double kStep = 1.0 / 64.0;
        constexpr int kStepsPerSecond = 64;
        constexpr int kSettleSteps = 5 * kStepsPerSecond;
        /// How far a resting shape may sit from where its sides touch, in scene units: Box2D lets shapes overlap by its slop
        constexpr float kRestTolerance = 1.0f;

        constexpr StringView kWorld = R"(<node name="World"><components><component type="PhysicsWorld2DComponent"/></components></node>)";

        /// A floor whose top is at y = 400
        constexpr StringView kFloor = R"(<node name="Floor"><components><component type="TransformComponent" x="0" y="400"/><component type="RectComponent" width="800" height="40"/>
            <component type="RigidBodyComponent" bodyType="Static"/><component type="BoxColliderComponent"/></components></node>)";

        /// A ball of radius 20 above the floor: at rest on it the corner of its box is at y = 360
        constexpr StringView kBall = R"(<node name="Ball"><components><component type="TransformComponent" x="380" y="100"/><component type="RectComponent" width="40" height="40"/>
            <component type="RigidBodyComponent"/><component type="SphereColliderComponent"/></components></node>)";

        constexpr StringView kRound = R"(<component type="SphereColliderComponent"/>)";

        /// A ball like kBall at (@p x, @p y), with the attributes @p body of its body and @p collider as the element of its shape
        String BallNode(StringView name, float x, float y, StringView body = {}, StringView collider = kRound) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}"/><component type="RectComponent" width="40" height="40"/>
                <component type="RigidBodyComponent" {}/>{}</components></node>)",
                          name, x, y, body, collider);
        }

        class PhysicsWorld2DTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                CoreManager::GetTime().Reset();
                CoreManager::GetTime().SetFixedDeltaTime(kStep);
            }

            void TearDown() override {
                _manager.Reset();
                CoreManager::GetTime().SetFixedDeltaTime(Time::kDefaultFixedDeltaTime);
                CoreManager::GetTime().Reset();
            }

            void LoadXml(StringView xml) {
                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(xml));
                _manager = BECore::New<SceneManager>();
                _manager->Deserialize(deserializer);
                ASSERT_FALSE(deserializer.HasErrors());
                _manager->Initialize();
            }

            void Load(StringView nodes) {
                ASSERT_NO_FATAL_FAILURE(LoadXml(SceneConfigText(nodes)));
            }

            Scene& Main() const {
                return Require(_manager->GetSceneByName("Main"_intern));
            }

            SceneNode& Node(StringView name) const {
                return Require(FindNodeBelow<SceneNode>(Main().GetRootNode(), name));
            }

            template <typename T>
            T& Component(StringView node) const {
                return Require(Node(node).GetComponent<T>());
            }

            Vec2 PositionOf(StringView node) const {
                return Require(Node(node).FindTransform()).GetPosition2D();
            }

            PhysicsWorld2D& Physics() const {
                return Main().GetOrMakeSystem<PhysicsWorld2D>();
            }

            /// The Box2D world, null while there is none
            b2WorldId World() const {
                return Physics().GetState().world;
            }

            b2Counters Counters() const {
                return b2World_GetCounters(World());
            }

            void Step(int steps = 1) {
                for (int i = 0; i < steps; ++i) {
                    CoreManager::GetTime().Advance(kStep);
                    _manager->UpdateAll();
                }
            }

            /// A node read from @p xml, put under the root of the scene
            SceneNode& Insert(StringView xml) {
                pugi::xml_document document;
                EXPECT_TRUE(document.load_buffer(xml.data(), xml.size()));
                IntrusivePtr<SceneNode> node = DeserializeNode(document.document_element(), "test");
                SceneNode& inserted = Require(node);
                EXPECT_TRUE(Main().InsertNode(eastl::move(node)));
                return inserted;
            }

            IntrusivePtr<SceneManager> _manager;
        };

    }  // namespace

    TEST_F(PhysicsWorld2DTest, ABallOfASceneFileComesToRestOnItsFloor) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, kFloor, kBall)));

        Step(kSettleSteps);

        EXPECT_NEAR(PositionOf("Ball").x, 380.0f, kRestTolerance);
        EXPECT_NEAR(PositionOf("Ball").y, 360.0f, kRestTolerance);
        EXPECT_EQ(PositionOf("Floor").y, 400.0f);
        EXPECT_FALSE(Component<RigidBodyComponent>("Ball").IsAwake());
    }

    TEST_F(PhysicsWorld2DTest, GravityIsInMetresAndAMetreIsUnitsPerMeterOfTheScene) {
        ASSERT_NO_FATAL_FAILURE(Load(Format(R"(<node name="World"><components><component type="PhysicsWorld2DComponent" unitsPerMeter="50"><gravity x="0" y="10"/></component></components></node>{})",
                                            BallNode("Free", 0.0f, 0.0f))));

        Step(kStepsPerSecond);

        // A second of 10 m/s^2 is 5 m, a little more by the steps of the integration
        EXPECT_NEAR(PositionOf("Free").y, 251.0f, 1.0f);
        RigidBodyComponent& body = Component<RigidBodyComponent>("Free");
        EXPECT_NEAR(body.GetLinearVelocity().y, 500.0f, 0.1f);

        PhysicsWorld2DComponent& world = Component<PhysicsWorld2DComponent>("World");
        world.SetGravity({});
        const float before = PositionOf("Free").y;
        Step(kStepsPerSecond);
        EXPECT_NEAR(PositionOf("Free").y - before, 500.0f, 0.5f);

        world.SetUnitsPerMeter(100.0f);
        EXPECT_FALSE(Physics().IsBuilt());
        Step();
        EXPECT_TRUE(Physics().IsBuilt());
        // Built anew from the components, whose velocity was never written
        EXPECT_EQ(body.GetLinearVelocity().y, 0.0f);
    }

    TEST_F(PhysicsWorld2DTest, AKinematicBodyGoesByItsVelocityAndTheVelocityOfABodyIsTheLiveOne) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld, BallNode("Mover", 0.0f, 0.0f, R"(bodyType="Kinematic")"))));
        RigidBodyComponent& body = Component<RigidBodyComponent>("Mover");
        body.SetLinearVelocity({64.0f, 0.0f, 0.0f});
        EXPECT_FALSE(body.IsAwake());

        Step(kStepsPerSecond);

        EXPECT_NEAR(PositionOf("Mover").x, 64.0f, 0.01f);
        EXPECT_EQ(PositionOf("Mover").y, 0.0f);
        EXPECT_TRUE(body.IsAwake());

        body.SetLinearVelocity({0.0f, 128.0f, 0.0f});
        body.SetAngularVelocity({0.0f, 0.0f, 1.0f});
        EXPECT_EQ(body.GetLinearVelocity(), (Vec3{0.0f, 128.0f, 0.0f}));
        Step(kStepsPerSecond);
        EXPECT_NEAR(PositionOf("Mover").y, 128.0f, 0.01f);
        EXPECT_NEAR(Require(Node("Mover").FindTransform()).GetRotationDegrees(), 57.2958f, 0.01f);
    }

    TEST_F(PhysicsWorld2DTest, ABox2dWorldLivesFromTheFirstStepUntilItsComponentLeaves) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, kFloor, kBall)));
        EXPECT_FALSE(Physics().IsBuilt());

        Step();
        ASSERT_TRUE(Physics().IsBuilt());
        EXPECT_EQ(Counters().bodyCount, 2);
        EXPECT_EQ(Counters().shapeCount, 2);

        // A second world component waits: the first one's settings stay
        SceneNode& other = Insert(R"(<node name="Other"><components><component type="PhysicsWorld2DComponent"><gravity x="0" y="-5"/></component></components></node>)");
        const b2WorldId first = World();
        Step();
        EXPECT_EQ(b2World_GetGravity(World()).y, 9.81f);

        Node("World").RemoveComponent("PhysicsWorld2DComponent"_intern);
        EXPECT_FALSE(Physics().IsBuilt());
        EXPECT_FALSE(b2World_IsValid(first));

        Step();
        ASSERT_TRUE(Physics().IsBuilt());
        EXPECT_EQ(b2World_GetGravity(World()).y, -5.0f);

        const b2WorldId second = World();
        Main().GetRootNode().RemoveChild(&other);
        EXPECT_FALSE(b2World_IsValid(second));
        Step();
        EXPECT_FALSE(Physics().IsBuilt());
    }

    TEST_F(PhysicsWorld2DTest, BodiesAndShapesFollowTheComponentsOfALiveScene) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, kFloor, kBall)));
        Step();

        SceneNode& late = Insert(BallNode("Late", 100.0f, 100.0f));
        Step(2);
        EXPECT_EQ(Counters().bodyCount, 3);
        EXPECT_EQ(Counters().shapeCount, 3);
        EXPECT_GT(PositionOf("Late").y, 100.0f);

        // The shapes of a body go with it, and a collider waits for the next one
        late.RemoveComponent("RigidBodyComponent"_intern);
        EXPECT_EQ(Counters().bodyCount, 2);
        EXPECT_EQ(Counters().shapeCount, 2);
        Step();
        EXPECT_EQ(Counters().shapeCount, 2);
        late.AddComponent(BECore::New<RigidBodyComponent>());
        Step();
        EXPECT_EQ(Counters().bodyCount, 3);
        EXPECT_EQ(Counters().shapeCount, 3);

        late.RemoveComponent("SphereColliderComponent"_intern);
        EXPECT_EQ(Counters().bodyCount, 3);
        EXPECT_EQ(Counters().shapeCount, 2);

        // Without a transform there is no body
        late.RemoveComponent("TransformComponent"_intern);
        Step();
        EXPECT_EQ(Counters().bodyCount, 2);
        late.AddComponent(BECore::New<TransformComponent>());
        Step();
        EXPECT_EQ(Counters().bodyCount, 3);

        Main().GetRootNode().RemoveChild(&Node("Ball"));
        EXPECT_EQ(Counters().bodyCount, 2);
        EXPECT_EQ(Counters().shapeCount, 1);
        Step();
        EXPECT_EQ(Counters().shapeCount, 1);
    }

    TEST_F(PhysicsWorld2DTest, ADeadSceneLeavesNothingOfBox2d) {
        const Box2dMemoryStats before = Box2dRuntime::GetMemoryStats();
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, kFloor, kBall)));
        Step(kSettleSteps);
        const b2WorldId world = World();
        EXPECT_GT(Box2dRuntime::GetMemoryStats().liveBlocks, before.liveBlocks);

        _manager.Reset();

        EXPECT_FALSE(b2World_IsValid(world));
        EXPECT_EQ(Box2dRuntime::GetMemoryStats().liveBlocks, before.liveBlocks);
        EXPECT_EQ(Box2dRuntime::GetMemoryStats().liveBytes, before.liveBytes);
    }

    TEST_F(PhysicsWorld2DTest, ARestoredSnapshotRunsAsTheFirstTimeDid) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}", kWorld, kFloor, kBall, BallNode("Second", 395.0f, 20.0f), BallNode("Third", 370.0f, -60.0f))));
        const String start = AuthoredNodesText(Main().GetRootNode());
        const SceneStateSnapshot snapshot = SceneStateSnapshot::Capture(*_manager);

        Step(2 * kStepsPerSecond);
        const String first = AuthoredNodesText(Main().GetRootNode());
        EXPECT_NE(first, start);

        ASSERT_TRUE(snapshot.Restore(*_manager));
        EXPECT_FALSE(Physics().IsBuilt());
        EXPECT_EQ(AuthoredNodesText(Main().GetRootNode()), start);

        Step(2 * kStepsPerSecond);
        EXPECT_EQ(AuthoredNodesText(Main().GetRootNode()), first);
    }

    TEST_F(PhysicsWorld2DTest, ADisabledBodyColliderAndWorldTakeNoPart) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld, kFloor, kBall, BallNode("Frozen", 100.0f, 100.0f, R"(enabled="false")"))));

        Step(kSettleSteps);
        EXPECT_EQ(PositionOf("Frozen").y, 100.0f);
        ASSERT_NEAR(PositionOf("Ball").y, 360.0f, kRestTolerance);
        // With the shape of the floor gone the ball falls through it
        Component<BoxColliderComponent>("Floor").SetEnabled(false);
        Step(kStepsPerSecond);
        EXPECT_GT(PositionOf("Ball").y, 500.0f);
        EXPECT_EQ(Counters().shapeCount, 2);
        Component<BoxColliderComponent>("Floor").SetEnabled(true);
        Step();
        EXPECT_EQ(Counters().shapeCount, 3);

        RigidBodyComponent& body = Component<RigidBodyComponent>("Frozen");
        body.SetLinearVelocity({64.0f, 0.0f, 0.0f});
        EXPECT_EQ(body.GetLinearVelocity().x, 64.0f);
        body.SetEnabled(true);
        Step(8);
        EXPECT_NEAR(PositionOf("Frozen").x, 108.0f, 0.01f);
        const float falling = PositionOf("Frozen").y;
        EXPECT_GT(falling, 100.0f);
        body.SetEnabled(false);
        Step(8);
        EXPECT_EQ(PositionOf("Frozen").y, falling);

        body.SetEnabled(true);
        Component<PhysicsWorld2DComponent>("World").SetEnabled(false);
        Step(8);
        EXPECT_EQ(PositionOf("Frozen").y, falling);
        Component<PhysicsWorld2DComponent>("World").SetEnabled(true);
        Step();
        EXPECT_GT(PositionOf("Frozen").y, falling);
    }

    TEST_F(PhysicsWorld2DTest, TwoShapesMeetOnlyWhenEachLayerIsInTheMaskOfTheOther) {
        constexpr StringView kGround = R"(<node name="Ground"><components><component type="TransformComponent" x="0" y="400"/><component type="RectComponent" width="800" height="40"/>
            <component type="RigidBodyComponent" bodyType="Static"/><component type="BoxColliderComponent" collisionLayer="Ground"><collisionMask><item value="Default"/><item value="Solid"/></collisionMask></component></components></node>)";
        constexpr StringView kLooksAway = R"(<component type="SphereColliderComponent" collisionLayer="Solid"><collisionMask><item value="Other"/></collisionMask></component>)";
        constexpr StringView kNotSeen = R"(<component type="SphereColliderComponent" collisionLayer="Other"/>)";
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}{}{}", kWorld, kGround, BallNode("Meets", 100.0f, 300.0f), BallNode("LooksAway", 300.0f, 300.0f, {}, kLooksAway), BallNode("NotSeen", 500.0f, 300.0f, {}, kNotSeen))));

        Step(kSettleSteps);

        EXPECT_NEAR(PositionOf("Meets").y, 360.0f, kRestTolerance);
        EXPECT_GT(PositionOf("LooksAway").y, 500.0f);
        EXPECT_GT(PositionOf("NotSeen").y, 500.0f);
    }

    TEST_F(PhysicsWorld2DTest, ALayerPastTheLastBitMeetsNothingAndIsOneError) {
        PhysicsLayers layers;
        EXPECT_EQ(layers.GetBit({}), layers.GetBit("Default"_intern));
        uint64_t all = layers.GetBit({});
        for (size_t i = 1; i < PhysicsLayers::kMaxLayers; ++i) {
            const uint64_t bit = layers.GetBit(PoolString::Intern(Format("Layer{}", i)));
            EXPECT_EQ(all & bit, 0u);
            all |= bit;
        }
        EXPECT_EQ(all, ~uint64_t{0});

        LogRecorder log;
        EXPECT_EQ(layers.GetBit("OneTooMany"_intern), 0u);
        EXPECT_EQ(layers.GetBit("TwoTooMany"_intern), 0u);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"collision layers"}), 1u);
    }

    TEST_F(PhysicsWorld2DTest, ABodyUnderATurnedScaledStaticParentFallsStraightDownTheScene) {
        constexpr StringView kRig =
            R"(<node name="Rig"><components><component type="TransformComponent" x="100" y="100" scaleX="2" scaleY="2"><rotation x="0" y="0" z="0.70710678" w="0.70710678"/></component>
            <component type="RigidBodyComponent" bodyType="Static"/></components><children>
            <node name="Weight"><components><component type="TransformComponent" x="10" y="0"/><component type="RectComponent" width="10" height="10"/>
            <component type="RigidBodyComponent"><angularVelocity x="0" y="0" z="1"/></component><component type="SphereColliderComponent"/></components></node></children></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld, kRig)));
        const TransformComponent& weight = Require(Node("Weight").FindTransform());
        const Vec2 pivot{5.0f, 5.0f};
        const Vec2 start = weight.GetWorld2D().TransformPoint(pivot);
        EXPECT_NEAR(start.x, 90.0f, 0.001f);
        EXPECT_NEAR(start.y, 130.0f, 0.001f);

        Step(kStepsPerSecond);

        const Vec2 end = weight.GetWorld2D().TransformPoint(pivot);
        EXPECT_NEAR(end.x, start.x, 0.01f);
        EXPECT_NEAR(end.y - start.y, 492.4f, 1.0f);
        // The fall is along the x of the parent, which is turned a quarter, at half the length
        EXPECT_NEAR(weight.GetPosition2D().x, 10.0f + (end.y - start.y) / 2.0f, 0.01f);
        EXPECT_NEAR(weight.GetPosition2D().y, 0.0f, 0.01f);
        EXPECT_NEAR(weight.GetRotationDegrees(), 57.2958f, 0.01f);
    }

    TEST_F(PhysicsWorld2DTest, AWorldStepsWithTheThreadsOfThePoolUnlessToldOtherwise) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld, kBall)));
        const ThreadPool* const pool = CoreManager::GetTaskManager().GetThreadPool();
        ASSERT_NE(pool, nullptr);
        const size_t poolThreads = pool->GetThreadCount();
        Step();
        EXPECT_EQ(b2World_GetWorkerCount(World()), static_cast<int>(eastl::min<size_t>(poolThreads + 1, B2_MAX_WORKERS)));

        Physics().SetThreadCount(2);
        Component<PhysicsWorld2DComponent>("World").SetSubSteps(2);
        Step();
        EXPECT_EQ(b2World_GetWorkerCount(World()), poolThreads > 0 ? 2 : 1);
    }

    TEST_F(PhysicsWorld2DTest, AClientReadsAndWritesAFlatVectorOfALiveWorld) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld, BallNode("Free", 0.0f, 0.0f))));
        ControlService service;
        RegisterSceneControl(service, [this] { return &Main(); });
        Step();

        // The z that no file holds is still a member
        const ControlReply read = CallControlText(service, 1, "scene_get", R"({"node":"World","component":"PhysicsWorld2DComponent","path":"gravity.z"})");
        ASSERT_TRUE(read.IsOk()) << read.ErrorMessage().c_str();
        EXPECT_EQ(RawOf(read.Result(), "value"), "0.0");
        const ControlReply written = CallControlText(service, 2, "scene_set", R"({"node":"World","component":"PhysicsWorld2DComponent","path":"gravity.y","value":-20})");
        ASSERT_TRUE(written.IsOk()) << written.ErrorMessage().c_str();
        EXPECT_EQ(b2World_GetGravity(World()).y, -20.0f);
    }

    TEST_F(PhysicsWorld2DTest, TheComponentsReadBackFromXmlAndBinaryWithNoZInAFlatVector) {
        constexpr StringView kContent = R"(<node name="Full"><components><component type="PhysicsWorld2DComponent" unitsPerMeter="32" subSteps="6"><gravity x="1" y="2" z="3"/></component>
            <component type="RigidBodyComponent" bodyType="Kinematic" linearDamping="0.5" angularDamping="0.25" gravityScale="2" fixedRotation="true" bullet="true" sleepAllowed="false"><linearVelocity x="4" y="5"/></component>
            <component type="BoxColliderComponent" density="2" friction="0.1" restitution="0.2" sensor="true" collisionLayer="Walls"><offset x="6" y="7"/><size x="8" y="9"/><collisionMask><item value="Default"/><item value="Walls"/></collisionMask></component>
            <component type="SphereColliderComponent" radius="11" enabled="false"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(kContent));
        const Vector<String> components = ComponentTexts(Node("Full"));
        ASSERT_EQ(components.size(), 4u);
        EXPECT_NE(components[0].find(R"(<gravity x="1" y="2" z="3")"), String::npos) << components[0].c_str();
        for (size_t i = 1; i < components.size(); ++i) {
            EXPECT_EQ(components[i].find(" z=\""), String::npos) << components[i].c_str();
        }

        XmlSerializer xml;
        _manager->Serialize(xml);
        const String saved = xml.SaveToString();
        BinarySerializer binary;
        Node("Full").Serialize(binary);
        const Vector<uint8_t> bytes = binary.GetData();

        ASSERT_NO_FATAL_FAILURE(LoadXml(saved));
        EXPECT_EQ(ComponentTexts(Node("Full")), components);

        BinaryDeserializer reader;
        ASSERT_TRUE(reader.LoadFromView(bytes.data(), bytes.size()));
        const IntrusivePtr<SceneNode> read = DeserializeNode(reader, "binary");
        EXPECT_EQ(ComponentTexts(Require(read)), components);

        // An element without a z gives 0, whatever the value held
        PhysicsVec3 held{0.0f, 0.0f, 5.0f};
        XmlDeserializer flat;
        ASSERT_TRUE(flat.LoadFromString(R"(<v x="1" y="2"/>)"));
        held.Deserialize(flat);
        EXPECT_EQ(held, (PhysicsVec3{1.0f, 2.0f, 0.0f}));
    }

}  // namespace BECore::Tests
