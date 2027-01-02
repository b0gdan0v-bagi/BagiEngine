// The height field collider of a terrain: it is the surface that is drawn, it follows every change of the terrain, what it refuses, and its shape made
// before the tile goes into the scene.
// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Core/StreamOut.h>
// clang-format on
#include <BECore/Control/ControlService.h>
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/Scene/NodePreparation.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <Common/HeldWorkers.h>
#include <Common/Printers.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/TerrainColliderComponent.h>
#include <Physics/Jolt/JoltRuntime.h>
#include <Physics/Jolt/TerrainShape3D.h>
#include <TaskSystem/TaskManager.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 17;
        constexpr float kSize = 16.0f;
        constexpr float kSurface = 0.01f;  // how far a ray may hit from the height the terrain answers, in metres
        constexpr float kRest = 0.05f;     // how far a resting shape may sit from where its sides touch: Jolt lets shapes overlap by its slop
        constexpr int kSettle3D = 5 * kStepsPerSecond;

        constexpr StringView kStatic = R"(<component type="RigidBodyComponent" bodyType="Static"/>)";
        constexpr StringView kGround = R"(<component type="TerrainComponent"><size x="16" y="16"/></component>)";
        constexpr StringView kCollider = R"(<component type="TerrainColliderComponent"/>)";

        String LandNode(StringView name, StringView components, StringView transform = {}) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" {}/>{}</components></node>)", name, transform, components);
        }

        /// Land with a body, its ground and the collider of it
        String SolidLand(StringView name, StringView transform = {}) {
            return LandNode(name, Format("{}{}{}", kStatic, kGround, kCollider), transform);
        }

        /// Heights that differ between the two diagonals of most cells, so that the other triangulation would be told apart
        Vector<float> Bumps() {
            Vector<float> samples;
            for (uint32_t row = 0; row < kSide; ++row) {
                for (uint32_t column = 0; column < kSide; ++column) {
                    samples.push_back(0.6f * static_cast<float>((column * 7 + row * 13 + column * row) % 5));
                }
            }
            return samples;
        }

        class ByteWriter final : public JPH::StreamOut {
        public:
            void WriteBytes(const void* data, size_t count) override {
                _bytes.append(static_cast<const char*>(data), count);
            }
            bool IsFailed() const override {
                return false;
            }
            const String& GetBytes() const {
                return _bytes;
            }

        private:
            String _bytes;
        };

        /// What Jolt saves of @p shape, without the user data that names its collider
        String BinaryState(const JPH::Shape& shape) {
            JPH::Shape& open = const_cast<JPH::Shape&>(shape);
            const uint64_t name = open.GetUserData();
            open.SetUserData(0);
            ByteWriter writer;
            open.SaveBinaryState(writer);
            open.SetUserData(name);
            return writer.GetBytes();
        }

        class PhysicsTerrainCollider3DTest : public PhysicsContactScene3DTest {
        protected:
            void SetHeights(StringView node, Vector<float> samples) {
                ASSERT_TRUE(Component<TerrainComponent>(node).SetHeights(std::move(samples), kSide).has_value());
            }

            void SetFlat(StringView node, float height) {
                SetHeights(node, Vector<float>(size_t{kSide} * kSide, height));
            }

            const PhysicsColliderRecord3D& Record(StringView node) const {
                return Physics3D().GetState().colliders.Get(Component<TerrainColliderComponent>(node));
            }

            /// The height a ray from above hits at (@p x, @p z); requires a hit
            float RayHeight(float x, float z) const {
                const Optional<PhysicsQueryHit> hit = Physics3D().RayCast({x, 100.0f, z}, {x, -100.0f, z});
                EXPECT_TRUE(hit) << "no hit at " << x << ", " << z;
                return hit ? hit->point.y : 0.0f;
            }

            /// Casts at a lattice of points over the tile of @p node, which misses the samples and the diagonals of the cells
            void ExpectRaysOnTheGround(StringView node) const {
                const Vec3 middle = Component<TerrainComponent>(node).GetPlacement();
                size_t compared = 0;
                for (float z = -0.5f * kSize + 0.13f; z < 0.5f * kSize; z += 0.71f) {
                    for (float x = -0.5f * kSize + 0.29f; x < 0.5f * kSize; x += 0.53f) {
                        const Optional<float> ground = FindTerrainHeight(Main(), middle.x + x, middle.z + z);
                        ASSERT_TRUE(ground);
                        ASSERT_NEAR(RayHeight(middle.x + x, middle.z + z), *ground, kSurface) << "at " << x << ", " << z;
                        ++compared;
                    }
                }
                EXPECT_GT(compared, 500u);
            }

            void TearDown() override {
                _held.reset();
                CoreManager::GetControlService().SetManualClock(false);
                PhysicsContactScene3DTest::TearDown();
            }

            /// The bumps with a road over them, in no scene
            IntrusivePtr<SceneNode> MakePiece(StringView name, StringView transform = {}) const {
                XmlDeserializer reader;
                EXPECT_TRUE(reader.LoadFromString(SolidLand(name, transform)));
                IntrusivePtr<SceneNode> node = DeserializeNode(reader, "the piece");
                TerrainComponent& ground = GroundOf(node);
                TerrainStrip road;
                road.points = {{-8.0f, 1.0f, -3.0f}, {8.0f, 2.0f, 2.0f}};
                road.width = 3.0f;
                ground._strips = {road};
                EXPECT_TRUE(ground.SetHeights(Bumps(), kSide).has_value());
                return node;
            }

            static TerrainComponent& GroundOf(const IntrusivePtr<SceneNode>& node) {
                return Require(Require(node).GetComponent<TerrainComponent>());
            }

            static TerrainColliderComponent& ColliderOf(const IntrusivePtr<SceneNode>& node) {
                return Require(Require(node).GetComponent<TerrainColliderComponent>());
            }

            /// The shape made ahead for @p node; requires one
            static JPH::ShapeRefC AheadOf(const IntrusivePtr<SceneNode>& node) {
                const IntrusivePtr<TerrainShapeBuild3D>& ahead = ColliderOf(node).GetTerrainAhead();
                const bool isMade = ahead && ahead->IsDone() && ahead->GetResult().has_value();
                EXPECT_TRUE(isMade);
                return isMade ? JPH::ShapeRefC(ahead->GetResult()->shape.GetPtr()) : JPH::ShapeRefC();
            }

            /// From here on no background task runs, until LetGo()
            void HoldTasks() {
#if !BE_SINGLE_THREAD
                _held.emplace(*TaskManager::GetInstance().GetThreadPool(), true);
                ASSERT_TRUE(_held->AllHeld());
#endif
            }

            void LetGo() {
                _held.reset();
            }

            static void RunSlices() {
                if (TaskScheduler* const scheduler = TaskManager::GetInstance().GetScheduler()) {
                    scheduler->ProcessBackgroundSlices(TaskManager::GetInstance().GetFrameBudget());
                }
            }

            bool Ask(const IntrusivePtr<SceneNode>& node) const {
                return PrepareSubtree(Main(), Require(node));
            }

            bool Prepare(const IntrusivePtr<SceneNode>& node) const {
                return WaitUntil([&] {
                    RunSlices();
                    return Ask(node);
                });
            }

            /// Asks until the ground of @p node is there and its shape waits for a task, which none runs from then on
            void HoldShape(const IntrusivePtr<SceneNode>& node) {
                ASSERT_TRUE(WaitUntil([&] {
                    RunSlices();
                    HoldTasks();
                    EXPECT_FALSE(Ask(node));
                    if (ColliderOf(node).GetTerrainAhead()) {
                        return true;
                    }
                    LetGo();
                    return false;
                }));
            }

            Optional<HeldWorkers> _held;

            static size_t CountErrors(const ContentFindings& findings, StringView node) {
                size_t count = 0;
                for (const ContentFinding& finding : findings.GetKept()) {
                    count += finding.severity == ContentSeverity::Error && finding.node == node ? 1 : 0;
                }
                return count;
            }
        };

    }  // namespace

    TEST_F(PhysicsTerrainCollider3DTest, ARayHitsTheHeightTheTerrainAnswersAlsoInTheBedOfAStrip) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, SolidLand("Land", R"(x="3" y="1" z="-2")"))));
        TerrainComponent& ground = Component<TerrainComponent>("Land");
        TerrainStrip road;
        road.points = {{-8.0f, 1.0f, -3.0f}, {0.0f, 1.5f, 1.0f}, {8.0f, 2.0f, 2.0f}};
        road.width = 3.0f;
        ground._strips = {road};
        ground.OnPropertyWritten("strips");
        ASSERT_NO_FATAL_FAILURE(SetHeights("Land", Bumps()));
        Step();

        ASSERT_TRUE(ground.GetHeightField().HasBed());
        ASSERT_NO_FATAL_FAILURE(ExpectRaysOnTheGround("Land"));
        // The two triangles of the first cell, whose corners the other diagonal would join
        for (const Vec2 point : {Vec2{-7.75f, -7.25f}, Vec2{-7.25f, -7.75f}}) {
            EXPECT_NEAR(RayHeight(3.0f + point.x, -2.0f + point.y), Require(ground.GetHeightAt(3.0f + point.x, -2.0f + point.y)), kSurface);
        }
    }

    TEST_F(PhysicsTerrainCollider3DTest, TurnsAndScalesOfTheNodesLeaveTheColliderWhereTheGroundIs) {
        // The body is above the tile, turned a quarter about Y and twice as large: the tile moves with it and keeps its turn and size
        const String tile = LandNode("Land", Format("{}{}", kGround, kCollider), R"(x="4" y="1" z="2")");
        ASSERT_NO_FATAL_FAILURE(Load(Format(R"({}<node name="Island"><components><component type="TransformComponent" x="5" scaleX="2" scaleY="2" scaleZ="2">
            <rotation x="0" y="0.70710678" z="0" w="0.70710678"/></component>{}</components><children>{}</children></node>)",
                                            kWorld3D, kStatic, tile)));
        ASSERT_NO_FATAL_FAILURE(SetHeights("Land", Bumps()));
        Step();
        ASSERT_NO_FATAL_FAILURE(ExpectRaysOnTheGround("Land"));

        Require(Node("Island").FindTransform()).SetRotation({0.0f, 0.0f, 0.0f, 1.0f});
        Step();
        ASSERT_NO_FATAL_FAILURE(ExpectRaysOnTheGround("Land"));
    }

    TEST_F(PhysicsTerrainCollider3DTest, ABallRestsOnTheGroundAndFallsWithItWhenTheTerrainChanges) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, SolidLand("Land"), ContactBall3D("Ball", 1.0f, 4.0f))));
        ASSERT_NO_FATAL_FAILURE(SetFlat("Land", 1.0f));
        Step(kSettle3D);
        EXPECT_NEAR(Require(Node("Ball").FindTransform()).GetPosition().y, 1.5f, kRest);
        const JPH::Shape* const kept = Record("Land").shape.GetPtr();
        ASSERT_TRUE(kept != nullptr);
        Step();
        EXPECT_EQ(Record("Land").shape.GetPtr(), kept) << "nothing changed";

        ASSERT_NO_FATAL_FAILURE(SetFlat("Land", -1.0f));
        Step(kSettle3D);
        EXPECT_NE(Record("Land").shape.GetPtr(), kept);
        EXPECT_NEAR(Require(Node("Ball").FindTransform()).GetPosition().y, -0.5f, kRest) << "the ball that slept on the ground woke";
    }

    TEST_F(PhysicsTerrainCollider3DTest, ATerrainThatIsSwitchedOffTakenOrReplacedShows) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, SolidLand("Land"))));
        Step();
        EXPECT_TRUE(Record("Land").shape == nullptr) << "no ground yet";
        ASSERT_NO_FATAL_FAILURE(SetFlat("Land", 1.0f));
        Step();
        ASSERT_TRUE(Record("Land").shape != nullptr);

        Component<TerrainComponent>("Land").SetEnabled(false);
        Step();
        EXPECT_TRUE(Record("Land").shape == nullptr);
        EXPECT_EQ(CountErrors(Validate(), "Land"), 0u) << "a ground switched off is no mistake";
        Component<TerrainComponent>("Land").SetEnabled(true);
        Step();
        ASSERT_TRUE(Record("Land").shape != nullptr);

        // Another component between two steps, with as many changes behind it as the one before
        Node("Land").RemoveComponent("TerrainComponent"_intern);
        IntrusivePtr<TerrainComponent> other = New<TerrainComponent>();
        other->_size = {kSize, kSize};
        Node("Land").AddComponent(other);
        ASSERT_NO_FATAL_FAILURE(SetFlat("Land", 3.0f));
        Step();
        EXPECT_NEAR(RayHeight(0.3f, 0.2f), 3.0f, kSurface);

        Node("Land").RemoveComponent("TerrainComponent"_intern);
        Step();
        EXPECT_TRUE(Record("Land").shape == nullptr);
    }

    TEST_F(PhysicsTerrainCollider3DTest, WhatIsNoGroundOfAStaticBodyIsOneErrorAndNoShape) {
        const String dynamic = LandNode("Dynamic", Format(R"(<component type="RigidBodyComponent"/>{}{})", kGround, kCollider));
        const String kinematic = LandNode("Kinematic", Format(R"(<component type="RigidBodyComponent" bodyType="Kinematic"/>{}{})", kGround, kCollider));
        const String sensor = LandNode("Sensor", Format(R"({}{}<component type="TerrainColliderComponent" sensor="true"/>)", kStatic, kGround));
        const String bare = LandNode("Bare", Format("{}{}", kStatic, kCollider));
        const String character = LandNode("Character", Format(R"(<component type="CharacterControllerComponent"/>{}{})", kGround, kCollider), R"(y="20")");
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}{}", kWorld3D, dynamic, kinematic, sensor, bare, character)));
        for (const StringView node : {"Dynamic", "Kinematic", "Sensor", "Character"}) {
            ASSERT_NO_FATAL_FAILURE(SetFlat(node, 0.0f));
        }
        Step();

        const ContentFindings findings = Validate();
        for (const StringView node : {"Dynamic", "Kinematic", "Sensor", "Bare"}) {
            EXPECT_TRUE(Record(node).shape == nullptr) << node.data();
            EXPECT_TRUE(Record(node).sensorShape == nullptr) << node.data();
        }
        // The terrain of a node without a height map is an error of its own
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Dynamic", "", "takes a Static body only"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Kinematic", "", "takes a Static body only"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Sensor", "sensor", "has no inside"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Bare", "", "has no TerrainComponent"), 1u);
        EXPECT_EQ(CountErrors(findings, "Bare"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Character", "", "nor can a terrain"), 1u);

        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld, SolidLand("Flat"))));
        const ContentFindings flat = Validate();
        EXPECT_EQ(CountFindings(flat, ContentSeverity::Error, "Flat", "", "a 3D shape"), 1u);
    }

    TEST_F(PhysicsTerrainCollider3DTest, TheFirstStepTakesTheShapeMadeAheadWhichIsTheOneItWouldMake) {
        ASSERT_NO_FATAL_FAILURE(Load(kWorld3D));
        Step();
        const IntrusivePtr<SceneNode> piece = MakePiece("Piece", R"(x="40" y="1")");
        ASSERT_TRUE(Prepare(piece));
        EXPECT_TRUE(Ask(piece)) << "it stays ready";
        const JPH::ShapeRefC ahead = AheadOf(piece);

        ASSERT_TRUE(Main().InsertNode(piece));
        Step();
        EXPECT_EQ(Record("Piece").shape, ahead);
        EXPECT_FALSE(ColliderOf(piece).GetTerrainAhead()) << "taken once";
        ASSERT_NO_FATAL_FAILURE(ExpectRaysOnTheGround("Piece"));
        Insert(ContactBall3D("Ball", 40.0f, 6.0f));
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::BeginTouch));
        static_cast<void>(Only(PhysicsContactKind::BeginTouch, "Piece", "Ball"));

        CoreManager::GetControlService().SetManualClock(true);
        const IntrusivePtr<SceneNode> twin = MakePiece("Twin", R"(x="-40" y="1")");
        EXPECT_TRUE(Ask(twin));
        EXPECT_FALSE(ColliderOf(twin).GetTerrainAhead()) << "a replay makes it in the step";
        ASSERT_TRUE(Main().InsertNode(twin));
        Step();
        const JPH::ShapeRefC made = Record("Twin").shape;
        ASSERT_TRUE(made != nullptr);
        EXPECT_NE(made, ahead);
        EXPECT_TRUE(BinaryState(*made) == BinaryState(*ahead));
    }

    TEST_F(PhysicsTerrainCollider3DTest, WhatChangedAfterThePreparationGetsTheShapeOfTheGroundAsItIs) {
        ASSERT_NO_FATAL_FAILURE(Load(kWorld3D));
        Step();
        const auto expectNewShape = [this](const auto& beforeTheAttach, const auto& afterIt) {
            const IntrusivePtr<SceneNode> piece = MakePiece("Piece");
            ASSERT_TRUE(Prepare(piece));
            const JPH::ShapeRefC ahead = AheadOf(piece);
            beforeTheAttach(GroundOf(piece));
            ASSERT_TRUE(Main().InsertNode(piece));
            afterIt(GroundOf(piece));
            Step();
            ASSERT_TRUE(Record("Piece").shape != nullptr);
            EXPECT_NE(Record("Piece").shape, ahead);
            EXPECT_FALSE(ColliderOf(piece).GetTerrainAhead()) << "nobody will take it any more";
            ASSERT_NO_FATAL_FAILURE(ExpectRaysOnTheGround("Piece"));
            Main().RemoveNodeLater(Require(piece));
            Step();
        };
        const auto nothing = [](TerrainComponent& /*ground*/) {};

        {
            SCOPED_TRACE("a strip before the attach");
            expectNewShape([](TerrainComponent& ground) { ground._strips[0].width = 6.0f; }, nothing);
        }
        {
            SCOPED_TRACE("the heights between the attach and the step");
            expectNewShape(nothing, [](TerrainComponent& ground) { ASSERT_TRUE(ground.SetHeights(Vector<float>(size_t{kSide} * kSide, 3.0f), kSide).has_value()); });
        }
        {
            SCOPED_TRACE("the scale of the world");
            expectNewShape([this](TerrainComponent& /*ground*/) { Component<PhysicsWorld3DComponent>("World3D").SetUnitsPerMeter(2.0f); }, nothing);
        }
    }

    TEST_F(PhysicsTerrainCollider3DTest, ATileThatGoesInBeforeItsShapeIsReadyIsSolidAtItsFirstStep) {
        ASSERT_NO_FATAL_FAILURE(Load(kWorld3D));
        const IntrusivePtr<SceneNode> piece = MakePiece("Piece");
        ASSERT_NO_FATAL_FAILURE(HoldShape(piece));
        ASSERT_TRUE(Main().InsertNode(piece));
        Step();
        ASSERT_NO_FATAL_FAILURE(ExpectRaysOnTheGround("Piece"));
    }

    TEST_F(PhysicsTerrainCollider3DTest, APieceGivenUpWhileItsShapeIsMadeLeavesNothingOfIt) {
        ASSERT_NO_FATAL_FAILURE(Load(kWorld3D));
        Step();
        const uint64_t before = JoltRuntime::GetMemoryStats().liveBlocks;
        IntrusivePtr<SceneNode> onTheWay = MakePiece("Piece");
        ASSERT_NO_FATAL_FAILURE(HoldShape(onTheWay));
        onTheWay.Reset();
        LetGo();

        IntrusivePtr<SceneNode> ready = MakePiece("Piece");
        ASSERT_TRUE(Prepare(ready));
        EXPECT_GT(JoltRuntime::GetMemoryStats().liveBlocks, before);
        ready.Reset();
        EXPECT_TRUE(WaitUntil([&] { return JoltRuntime::GetMemoryStats().liveBlocks == before; })) << "the task lets go of its handle a little later";
    }

    TEST_F(PhysicsTerrainCollider3DTest, APreviewBetweenTheAttachAndTheStepLeavesTheShapeMadeAheadToTheStep) {
        ASSERT_NO_FATAL_FAILURE(Load(kWorld3D));
        const IntrusivePtr<SceneNode> piece = MakePiece("Piece");
        ASSERT_TRUE(Prepare(piece));
        const JPH::ShapeRefC ahead = AheadOf(piece);
        ASSERT_TRUE(Main().InsertNode(piece));
        Insert(ContactBall3D("Ball", 0.0f, 6.0f));

        // The pick and the debug draw make one shape for both, while there is no world
        ASSERT_FALSE(Physics3D().IsBuilt());
        const Ray3 down{{0.3f, 50.0f, 0.2f}, {0.0f, -1.0f, 0.0f}};
        ASSERT_TRUE(Physics3D().FindPickShape(ColliderOf(piece), down, 100.0f));
        EXPECT_NE(Record("Piece").preview.shape, ahead);

        Step();
        EXPECT_EQ(Record("Piece").shape, ahead);
        ASSERT_TRUE(Physics3D().FindPickShape(ColliderOf(piece), down, 100.0f));
        ASSERT_NO_FATAL_FAILURE(StepUntil(PhysicsContactKind::BeginTouch));
        static_cast<void>(Only(PhysicsContactKind::BeginTouch, "Piece", "Ball"));
    }

    TEST_F(PhysicsTerrainCollider3DTest, ATileIsNotHeldUpForAShapeNoStepWouldTake) {
        const auto asksForNone = [this](const auto& change) {
            const IntrusivePtr<SceneNode> piece = MakePiece("Piece");
            change(piece);
            ASSERT_TRUE(Prepare(piece));
            EXPECT_FALSE(ColliderOf(piece).GetTerrainAhead());
        };
        ASSERT_NO_FATAL_FAILURE(Load(kWorld3D));
        {
            SCOPED_TRACE("the collider is off");
            asksForNone([](const IntrusivePtr<SceneNode>& piece) { ColliderOf(piece).SetEnabled(false); });
        }
        {
            SCOPED_TRACE("the ground is off");
            asksForNone([](const IntrusivePtr<SceneNode>& piece) { GroundOf(piece).SetEnabled(false); });
        }
        ASSERT_NO_FATAL_FAILURE(Load(kWorld));
        {
            SCOPED_TRACE("a 2D world");
            asksForNone([](const IntrusivePtr<SceneNode>& /*piece*/) {});
        }
    }

}  // namespace BECore::Tests
