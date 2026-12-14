#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Spatial/MeshRendererComponent.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <Common/LogRecorder.h>
#include <EASTL/algorithm.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/CapsuleColliderComponent.h>
#include <Physics/Components/ConvexHullColliderComponent.h>
#include <Physics/Components/MeshColliderComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/SphereColliderComponent.h>
#include <Physics/PhysicsSimulation.h>
#include <Physics/PhysicsWorld3D.h>
#include <Stress/BallField3D.h>
#include <Stress/Components/StressPhysics3DComponent.h>
#include <gtest/gtest.h>
#include <tests/StressSceneFixture.h>

namespace BECore::Stress::Tests {

    namespace {

        constexpr const char* kSceneName = "StressPhysics3D";
        /// The bodies of the scene besides the objects: the box; the static body of `Field` is one only when shelves give it shapes
        constexpr int32_t kBoxBody = 1;

        class StressPhysics3DTest : public StressSceneFixture {
        protected:
            void TearDown() override {
                StressSceneFixture::TearDown();
                CoreManager::GetResourceManager().ClearCache();
            }

            /// The scene with @p arguments; the models are read from the sources, since the app's own content is not mounted in the test environment
            void StartPhysics(const Vector<String>& arguments = {}, bool meshes = false) {
                CoreManager::GetResourceManager().ClearCache();
                Vector<String> all{"--stress-scene=physics3d"};
                all.insert(all.end(), arguments.begin(), arguments.end());
                ASSERT_NO_FATAL_FAILURE(StartGame(all));
                const Path models = ShippedSceneConfig().Parent().Parent() / "assets" / "models";
                const IntrusivePtr<StressPhysics3DComponent> component = Field().GetComponent<StressPhysics3DComponent>();
                ASSERT_TRUE(component);
                component->SetModelSources(PoolString::Intern((models / "physics_gem.glb").View()), PoolString::Intern((models / "physics_floor.glb").View()));
                component->_meshes = meshes;
            }

            /// Frames of one fixed step each
            void Step(int steps = 1) {
                for (int i = 0; i < steps; ++i) {
                    CoreManager::GetTime().Advance(CoreManager::GetTime().GetFixedDeltaTime());
                    _manager->UpdateAll();
                }
            }

            SceneNode& Field() const {
                return StressSceneFixture::Field(kSceneName);
            }

            SceneNode& Node(PoolString name) const {
                return StressSceneFixture::Node(kSceneName, name);
            }

            StressPhysics3DComponent& Component() const {
                return *Field().GetComponent<StressPhysics3DComponent>();
            }

            PhysicsWorld3D& World() const {
                return *GetScene(kSceneName).FindSystem<PhysicsWorld3D>();
            }

            static bool Ready() {
                return StressGame::GetActive()->IsReadyToMeasure();
            }

            /// Steps until the scene is ready to measure; the steps it took, @p limit when it is not by then
            int StepUntilReady(int limit) {
                int steps = 0;
                while (!Ready() && steps < limit) {
                    Step();
                    ++steps;
                }
                return steps;
            }

            /// The bodies the world has with @p count objects: a settled pile with more than a layer has the shelves' static body too
            static int32_t BodiesOf(uint32_t count, bool settled = false) {
                return static_cast<int32_t>(count) + kBoxBody + (settled && BallField3D(count).GetShelfCount(count) > 0 ? 1 : 0);
            }

            Vec3 BoxPosition() const {
                return Node("Box"_intern).GetComponent<TransformComponent>()->GetPosition();
            }

            /// The nodes of the objects, whatever their age, by their runtime numbers, which are given in the order the nodes are made
            Vector<uint64_t> ObjectIds() const {
                Vector<uint64_t> ids;
                for (const auto& node : Field().GetChildren()) {
                    if (node->GetName() == "Object"_intern) {
                        ids.push_back(node->GetRuntimeId());
                    }
                }
                eastl::sort(ids.begin(), ids.end());
                return ids;
            }

            /// How many of @p ids are objects still
            size_t Kept(const Vector<uint64_t>& ids) const {
                const Vector<uint64_t> now = ObjectIds();
                return static_cast<size_t>(eastl::count_if(ids.begin(), ids.end(), [&now](uint64_t id) { return eastl::binary_search(now.begin(), now.end(), id); }));
            }

            /// The nodes of the objects, the oldest first
            Vector<SceneNode*> Objects() const {
                Vector<SceneNode*> nodes;
                for (size_t i = 0; i < Component().GetObjectCount(); ++i) {
                    nodes.push_back(&Component().GetObjectNode(i));
                }
                return nodes;
            }

            /// Every object has the body and the one collider of @p shape, and there are @p count of them
            template <typename TCollider>
            void ExpectEveryObjectToBe(uint32_t count) const {
                const Vector<SceneNode*> nodes = Objects();
                ASSERT_EQ(nodes.size(), count);
                for (const SceneNode* node : nodes) {
                    EXPECT_TRUE(node->GetComponent<RigidBodyComponent>());
                    EXPECT_TRUE(node->GetComponent<TCollider>());
                }
            }

            /// The centre of every object is between the walls, where the box is now, and above its floor
            void ExpectEveryObjectInTheBox(uint32_t count) const {
                const Vec3 moved = BoxPosition();
                size_t outside = 0;
                size_t objects = 0;
                for (const auto& node : Field().GetChildren()) {
                    if (node->GetName() != "Object"_intern) {
                        continue;
                    }
                    ++objects;
                    const Vec3 at = node->GetComponent<TransformComponent>()->GetPosition() - moved;
                    const bool inside = at.x > -kBoxHalfExtent3D && at.x < kBoxHalfExtent3D && at.z > -kBoxHalfExtent3D && at.z < kBoxHalfExtent3D && at.y > 0.0f && at.y < kBoxHeight3D;
                    outside += inside ? 0 : 1;
                }
                EXPECT_EQ(objects, count);
                EXPECT_EQ(outside, 0u);
            }

            /// What the scene has of the kinds of a picture, anywhere below the root
            size_t Pictures() const {
                size_t found = 0;
                const auto walk = [&found](const auto& self, const SceneNode& node) -> void {
                    found += node.GetComponent<MeshRendererComponent>() ? 1 : 0;
                    found += node.GetComponent<ModelRendererComponent>() ? 1 : 0;
                    for (const auto& child : node.GetChildren()) {
                        self(self, *child);
                    }
                };
                walk(walk, GetScene(kSceneName).GetRootNode());
                return found;
            }

            void ExpectNoWarningOrError(const BECore::Tests::LogRecorder& log) const {
                LogEvent::Flush();
                EXPECT_EQ(log.Count(LogLevel::Warning, {}), 0u);
                EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
            }
        };

    }  // namespace

    TEST_F(StressPhysics3DTest, TheFlagOpensTheSceneWithABodyAndASphereForEveryCount) {
        StartPhysics({"--stress-count=64"});
        EXPECT_EQ(StressGame::GetActive()->GetSceneName(), "StressPhysics3D"_intern);
        Step();

        const PhysicsSimulationReport report = PhysicsSimulation::GetInstance().MakeReport();
        EXPECT_TRUE(report.built);
        EXPECT_EQ(report.bodies, BodiesOf(64));
        ExpectEveryObjectToBe<SphereColliderComponent>(64);
    }

    TEST_F(StressPhysics3DTest, EveryShapeMakesABodyAndItsColliderPerObject) {
        StartPhysics({"--stress-count=20", "--stress-physics-shape=box"});
        Step();
        ExpectEveryObjectToBe<BoxColliderComponent>(20);
        EXPECT_EQ(PhysicsSimulation::GetInstance().MakeReport().bodies, BodiesOf(20));
    }

    TEST_F(StressPhysics3DTest, ACapsuleShapeMakesCapsules) {
        StartPhysics({"--stress-count=20", "--stress-physics-shape=capsule"});
        Step();
        ExpectEveryObjectToBe<CapsuleColliderComponent>(20);
        EXPECT_EQ(PhysicsSimulation::GetInstance().MakeReport().bodies, BodiesOf(20));
    }

    TEST_F(StressPhysics3DTest, AHullShapeMakesHullsOfOneCookAtTheSizeOfTheObjects) {
        BECore::Tests::LogRecorder log;
        StartPhysics({"--stress-count=20", "--stress-physics-shape=hull"});
        Step();
        ExpectEveryObjectToBe<ConvexHullColliderComponent>(20);
        EXPECT_EQ(PhysicsSimulation::GetInstance().MakeReport().bodies, BodiesOf(20));
        EXPECT_EQ(World().GetModelCookCount(), 1u) << "colliders of one model and size share a cook";
        // The scale bakes into the shape, and is the one that makes the gem as far-reaching as an object
        const float scale = Objects().front()->GetComponent<TransformComponent>()->GetScale().x;
        EXPECT_NEAR(scale * kGemReach3D, BallField3D(20).GetRadius(), 1e-5f);
        ExpectNoWarningOrError(log);
    }

    TEST_F(StressPhysics3DTest, AMixedShapeMakesEveryKindInTurn) {
        StartPhysics({"--stress-count=16", "--stress-physics-shape=mixed"});
        Step();
        const Vector<SceneNode*> nodes = Objects();
        ASSERT_EQ(nodes.size(), 16u);
        size_t spheres = 0;
        size_t boxes = 0;
        size_t capsules = 0;
        size_t hulls = 0;
        for (const SceneNode* node : nodes) {
            spheres += node->GetComponent<SphereColliderComponent>() ? 1 : 0;
            boxes += node->GetComponent<BoxColliderComponent>() ? 1 : 0;
            capsules += node->GetComponent<CapsuleColliderComponent>() ? 1 : 0;
            hulls += node->GetComponent<ConvexHullColliderComponent>() ? 1 : 0;
        }
        EXPECT_EQ(spheres + boxes + capsules + hulls, 16u);
        EXPECT_GT(spheres, 0u);
        EXPECT_GT(boxes, 0u);
        EXPECT_GT(capsules, 0u);
        EXPECT_GT(hulls, 0u);
    }

    TEST_F(StressPhysics3DTest, TheWallsOfTheFileStandAroundTheBoxOfTheObjects) {
        StartPhysics({"--stress-count=1"});
        const auto edge = [this](PoolString name, bool far, int axis) {
            for (const auto& node : Node("Box"_intern).GetChildren()) {
                if (node->GetName() == name) {
                    const Vec3 at = node->GetComponent<TransformComponent>()->GetPosition();
                    const Vec3 size = node->GetComponent<BoxColliderComponent>()->GetSize();
                    const float centre = axis == 0 ? at.x : (axis == 1 ? at.y : at.z);
                    const float half = 0.5f * (axis == 0 ? size.x : (axis == 1 ? size.y : size.z));
                    return far ? centre + half : centre - half;
                }
            }
            ADD_FAILURE() << "no part " << name.CStr();
            return 0.0f;
        };
        EXPECT_FLOAT_EQ(edge("Left"_intern, true, 0), -kBoxHalfExtent3D);
        EXPECT_FLOAT_EQ(edge("Right"_intern, false, 0), kBoxHalfExtent3D);
        EXPECT_FLOAT_EQ(edge("Back"_intern, true, 2), -kBoxHalfExtent3D);
        EXPECT_FLOAT_EQ(edge("Front"_intern, false, 2), kBoxHalfExtent3D);
        EXPECT_FLOAT_EQ(edge("Floor"_intern, true, 1), 0.0f);
        EXPECT_FLOAT_EQ(edge("Left"_intern, true, 1), kBoxHeight3D);
        EXPECT_FLOAT_EQ(edge("Left"_intern, true, 0) - edge("Left"_intern, false, 0), kBoxWallThickness3D);
    }

    TEST_F(StressPhysics3DTest, AChangedCountLaysThatManyObjectsAnewAndMovesTheRoomOfTheWorld) {
        StartPhysics({"--stress-count=10"});
        Step(20);
        for (const uint32_t count : {300u, 5u, 0u, 40u}) {
            SCOPED_TRACE(count);
            SetCount(count);
            Step();
            EXPECT_EQ(Component().GetObjectCount(), count);
            EXPECT_EQ(Field().GetChildren().size(), count);
            EXPECT_EQ(PhysicsSimulation::GetInstance().MakeReport().bodies, BodiesOf(count));
            EXPECT_EQ(Field().GetComponent<PhysicsWorld3DComponent>()->GetMaxBodies(), count + kBodyMargin3D);
        }
    }

    TEST_F(StressPhysics3DTest, TheShakenBoxKeepsEveryObjectInsideAwakeAndTouching) {
        constexpr int kSteps = 4 * static_cast<int>(kShakePeriodSteps3D);
        BECore::Tests::LogRecorder log;
        StartPhysics({"--stress-count=100", "--stress-physics-shape=mixed"});
        for (const uint32_t count : {100u, 1u, 600u}) {
            SCOPED_TRACE(count);
            SetCount(count);
            // Not a whole number of periods, so that the box is seen away from where it stands
            Step(kSteps + static_cast<int>(kShakePeriodSteps3D) / 4);
            ExpectEveryObjectInTheBox(count);
            const PhysicsSimulationReport report = PhysicsSimulation::GetInstance().MakeReport();
            // The objects and the box; the static body is never awake
            EXPECT_EQ(report.awakeBodies, static_cast<int32_t>(count) + 1);
            if (count > 1) {
                EXPECT_GT(report.contacts, 0);
            }
        }
        ExpectNoWarningOrError(log);
    }

    TEST_F(StressPhysics3DTest, TheShakeRepeatsWithoutDriftAndStartsAnewWithTheCount) {
        StartPhysics({"--stress-count=20"});
        const Vec3 rest = BoxPosition();
        const float radius = BallField3D(20).GetRadius();
        // Well past the rounding of one step, far inside what a drift of the periods would give
        const float tolerance = 0.01f * radius;
        for (const uint64_t steps : {15u, 30u, 10u * kShakePeriodSteps3D}) {
            Step(static_cast<int>(steps - World().GetStepCount() % steps));
            const Vec3 expected = rest + ShakeOffset3D(World().GetStepCount(), radius);
            const Vec3 at = BoxPosition();
            EXPECT_NEAR(at.x, expected.x, tolerance) << World().GetStepCount();
            EXPECT_NEAR(at.y, expected.y, tolerance) << World().GetStepCount();
            EXPECT_NEAR(at.z, expected.z, tolerance) << World().GetStepCount();
        }
        Step(7);
        SetCount(21);
        Step();
        const Vec3 first = rest + ShakeOffset3D(1, BallField3D(21).GetRadius());
        EXPECT_NEAR(BoxPosition().x, first.x, tolerance);
        EXPECT_NEAR(BoxPosition().y, first.y, tolerance);
        EXPECT_NEAR(BoxPosition().z, first.z, tolerance);
    }

    TEST_F(StressPhysics3DTest, SettledObjectsFallAsleepOnTheirShelvesAndAreReadyOnlyThen) {
        BECore::Tests::LogRecorder log;
        StartPhysics({"--stress-count=100", "--stress-physics-mode=settled"});
        for (const uint32_t count : {100u, 300u}) {
            SCOPED_TRACE(count);
            SetCount(count);
            const int steps = StepUntilReady(static_cast<int>(kSettled3DReadySteps) - 1);
            EXPECT_TRUE(Ready());
            EXPECT_LT(steps, static_cast<int>(kSettled3DReadySteps) - 1) << "asleep before the cap";
            const PhysicsSimulationReport report = PhysicsSimulation::GetInstance().MakeReport();
            EXPECT_EQ(report.awakeBodies, 0);
            EXPECT_GT(report.contacts, 0);
            // The shelves are shapes of the static body of `Field`, so no body of their own
            EXPECT_EQ(report.bodies, BodiesOf(count, true));
            ExpectEveryObjectInTheBox(count);
        }
        ExpectNoWarningOrError(log);
    }

    TEST_F(StressPhysics3DTest, TheShakenBoxIsReadyAfterItsStepsAndAgainAfterAChange) {
        StartPhysics({"--stress-count=20"});
        EXPECT_FALSE(Ready());
        EXPECT_EQ(StepUntilReady(1000), static_cast<int>(kShaken3DReadySteps) + 1);
        SetCount(30);
        EXPECT_FALSE(Ready());
        EXPECT_EQ(StepUntilReady(1000), static_cast<int>(kShaken3DReadySteps) + 1);
    }

    TEST_F(StressPhysics3DTest, ChurnWaitsUntilReadyAndThenReplacesTheOldestObjectsEveryStep) {
        constexpr size_t kObjects = 40;
        constexpr size_t kChurned = 3;
        StartPhysics({"--stress-count=40", "--stress-churn=3"});
        Step();
        const Vector<uint64_t> first = ObjectIds();
        Vector<uint64_t> before = first;
        while (!Ready()) {
            ASSERT_EQ(Kept(first), kObjects);
            before = ObjectIds();
            Step();
        }
        EXPECT_EQ(Kept(before), kObjects - kChurned);
        // The oldest go: those of the lowest numbers
        const Vector<uint64_t> now = ObjectIds();
        EXPECT_FALSE(eastl::binary_search(now.begin(), now.end(), before[kChurned - 1]));
        EXPECT_TRUE(eastl::binary_search(now.begin(), now.end(), before[kChurned]));
        Step(4);
        EXPECT_EQ(Kept(first), kObjects - 5 * kChurned);
        EXPECT_EQ(Component().GetObjectCount(), kObjects);
        EXPECT_EQ(PhysicsSimulation::GetInstance().MakeReport().bodies, BodiesOf(kObjects));
    }

    TEST_F(StressPhysics3DTest, AnObjectOfAChurnIsOfTheShapeAndAtTheRestPlaceOfTheOneItReplaces) {
        StartPhysics({"--stress-count=30", "--stress-churn=1000", "--stress-physics-mode=settled", "--stress-physics-shape=mixed"});
        ASSERT_LT(StepUntilReady(static_cast<int>(kSettled3DReadySteps)), static_cast<int>(kSettled3DReadySteps));
        const auto describe = [this] {
            Vector<Pair<Vec3, int>> all;
            for (const SceneNode* node : Objects()) {
                const int kind = (node->GetComponent<SphereColliderComponent>() ? 1 : 0) + (node->GetComponent<BoxColliderComponent>() ? 2 : 0) +
                                 (node->GetComponent<CapsuleColliderComponent>() ? 4 : 0) + (node->GetComponent<ConvexHullColliderComponent>() ? 8 : 0);
                all.emplace_back(node->GetComponent<TransformComponent>()->GetPosition(), kind);
            }
            eastl::sort(all.begin(), all.end(),
                        [](const auto& a, const auto& b) { return a.first.x != b.first.x ? a.first.x < b.first.x : (a.first.z != b.first.z ? a.first.z < b.first.z : a.first.y < b.first.y); });
            return all;
        };
        const Vector<uint64_t> ids = ObjectIds();
        const auto before = describe();
        const float tolerance = 0.1f * BallField3D(30).GetRadius();
        // A churn above the count replaces every object
        Step();
        EXPECT_EQ(Kept(ids), 0u);
        const auto after = describe();
        ASSERT_EQ(after.size(), before.size());
        for (size_t i = 0; i < after.size(); ++i) {
            EXPECT_NEAR(after[i].first.x, before[i].first.x, tolerance) << i;
            EXPECT_NEAR(after[i].first.y, before[i].first.y, tolerance) << i;
            EXPECT_NEAR(after[i].first.z, before[i].first.z, tolerance) << i;
            EXPECT_EQ(after[i].second, before[i].second) << i;
        }
    }

    TEST_F(StressPhysics3DTest, ASteadyChurnOfHullsCooksOnlyWhenNoHullOfTheSizeIsLeft) {
        // The cache keeps an entry while a collider uses it: replacing some of the hulls leaves the rest, which the entry serves
        StartPhysics({"--stress-count=40", "--stress-physics-shape=hull", "--stress-churn=3"});
        ASSERT_LT(StepUntilReady(1000), 1000);
        const uint32_t cooks = World().GetModelCookCount();
        Step(20);
        EXPECT_EQ(World().GetModelCookCount(), cooks);
    }

    TEST_F(StressPhysics3DTest, AChurnOfEveryHullCooksNoMoreAfterItsFirstReplacement) {
        // The finding of slice 3 (`Prune()` per sync pass): what the first replacement of a whole wave costs is read here, and what it costs the steps after
        StartPhysics({"--stress-count=10", "--stress-physics-shape=hull", "--stress-churn=10"});
        ASSERT_LT(StepUntilReady(1000), 1000);
        const uint32_t afterFirst = World().GetModelCookCount();
        Step(20);
        EXPECT_EQ(World().GetModelCookCount(), afterFirst);
    }

    TEST_F(StressPhysics3DTest, TheMeshFloorIsAMeshShapeOfTheKinematicBoxAndTheObjectsRestOnIt) {
        BECore::Tests::LogRecorder log;
        StartPhysics({"--stress-count=30", "--stress-physics-mode=settled", "--stress-physics-floor=mesh"});
        // Spheres roll on a slope whatever the friction, so the pile may not sleep: the cap of the settled mode ends the wait
        StepUntilReady(static_cast<int>(kSettled3DReadySteps) + 1);
        ASSERT_TRUE(Ready());

        const SceneNode& box = Node("Box"_intern);
        size_t meshes = 0;
        for (const auto& part : box.GetChildren()) {
            meshes += part->GetComponent<MeshColliderComponent>() ? 1 : 0;
        }
        EXPECT_EQ(meshes, 1u);
        EXPECT_EQ(PhysicsSimulation::GetInstance().MakeReport().bodies, BodiesOf(30, true)) << "a shape of the box's body, not a body";
        // The terrain is above the plane the box's own floor lies in, so an object that rests on it is above where it would on the box floor
        const float radius = BallField3D(30).GetRadius();
        float lowest = 1.0e9f;
        for (const SceneNode* node : Objects()) {
            lowest = eastl::min(lowest, node->GetComponent<TransformComponent>()->GetPosition().y - radius);
        }
        EXPECT_GT(lowest, 0.05f);
        ExpectNoWarningOrError(log);
    }

    TEST_F(StressPhysics3DTest, EveryShapeOnAMeshFloorHasContacts) {
        for (const char* shape : {"sphere", "box", "capsule", "hull", "mixed"}) {
            SCOPED_TRACE(shape);
            StartPhysics({"--stress-count=40", "--stress-physics-floor=mesh", Format("--stress-physics-shape={}", shape)});
            Step(static_cast<int>(kShaken3DReadySteps));
            const PhysicsSimulationReport report = PhysicsSimulation::GetInstance().MakeReport();
            EXPECT_EQ(report.bodies, BodiesOf(40));
            EXPECT_GT(report.contacts, 0);
            TearDown();
        }
    }

    TEST_F(StressPhysics3DTest, MeshesAddPicturesToObjectsFloorAndWallsAndNoMeshesAddNone) {
        StartPhysics({"--stress-count=12", "--stress-physics-shape=mixed", "--stress-physics-floor=mesh"}, true);
        Step();
        // An object each, the box's floor and its walls but the front one, and the model of the mesh floor
        EXPECT_EQ(Pictures(), 12u + 4u + 1u);
    }

    TEST_F(StressPhysics3DTest, WithoutMeshesTheSceneHoldsNothingToDrawAndLogsNothing) {
        BECore::Tests::LogRecorder log;
        StartPhysics({"--stress-count=12", "--stress-physics-shape=mixed", "--stress-physics-floor=mesh"});
        Step(5);
        _renderer->ClearCalls();
        _manager->DrawAll();
        EXPECT_EQ(Pictures(), 0u);
        ExpectNoWarningOrError(log);
    }

    TEST_F(StressPhysics3DTest, TheThreadsOfTheFlagAreThoseTheWorldRunsWith) {
        StartPhysics({"--stress-count=10", "--stress-physics-threads=1"});
        Step();
        EXPECT_EQ(World().GetThreadCount(), 1u);
    }

}  // namespace BECore::Stress::Tests
