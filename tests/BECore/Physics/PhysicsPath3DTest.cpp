// PhysicsWorld3D::FindPath(): a way on foot around what is solid and static, over floors, steps, slopes and terrain

#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/ScriptSceneFixture.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <Common/Printers.h>
#include <LuauHost/ScriptComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/TerrainColliderComponent.h>
#include <Physics/PhysicsQueries3D.h>
#include <cmath>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr float kNear = 0.05f;
        /// The radius and half a metre, the default reach of the default walker
        constexpr float kDefaultReach = 0.8f;

        float Across(const Vec3& from, const Vec3& to) {
            return std::hypot(to.x - from.x, to.z - from.z);
        }

        class PhysicsPath3DTest : public PhysicsContactScene3DTest {
        protected:
            /// The floor and @p nodes, stepped once so that the world is built
            void LoadOnFloor(StringView nodes) {
                ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, ContactFloor3D(), nodes)));
                Step();
            }

            Vector<Vec3> FindPath(const Vec3& from, const Vec3& to, const Optional<PhysicsPathOptions>& options = {}) const {
                Vector<Vec3> path;
                Physics3D().FindPath(from, to, options, path);
                return path;
            }

            /// True when a ball nearly as wide as the walker, at the height of its middle, meets nothing along the path
            bool IsClear(const Vector<Vec3>& path) const {
                const Vec3 middle{0.0f, 0.9f, 0.0f};
                for (size_t i = 1; i < path.size(); ++i) {
                    if (Physics3D().ShapeCast(PhysicsQueryShape::Sphere(0.25f), path[i - 1] + middle, path[i] + middle)) {
                        return false;
                    }
                }
                return true;
            }

            /// The z of the path where it crosses the plane of @p x; requires that it does
            static float CrossingZ(const Vector<Vec3>& path, float x) {
                for (size_t i = 1; i < path.size(); ++i) {
                    if ((path[i - 1].x - x) * (path[i].x - x) <= 0.0f && path[i - 1].x != path[i].x) {
                        return path[i - 1].z + (path[i].z - path[i - 1].z) * (x - path[i - 1].x) / (path[i].x - path[i - 1].x);
                    }
                }
                ADD_FAILURE() << "the path does not cross x = " << x;
                return 0.0f;
            }
        };

    }  // namespace

    TEST_F(PhysicsPath3DTest, OnOpenGroundItIsOneStraightLineFromUnderTheStartToWithinReach) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor({}));
        const Vec3 to{5.0f, 0.0f, 2.0f};

        const Vector<Vec3> path = FindPath({0.0f, 0.9f, 0.0f}, to);

        ASSERT_EQ(path.size(), 2u);
        EXPECT_NEAR(path.front().y, 0.0f, kNear);
        EXPECT_EQ(path.front().x, 0.0f);
        EXPECT_LE(Across(path.back(), to), kDefaultReach);
    }

    TEST_F(PhysicsPath3DTest, GoesRoundAWallAlsoOneThinnerThanTheGrid) {
        for (const float thickness : {1.0f, 0.02f}) {
            ASSERT_NO_FATAL_FAILURE(LoadOnFloor(StaticBox3D("Wall", {3.15f, 1.0f, 0.0f}, {thickness, 2.0f, 6.0f})));
            const Vec3 to{6.0f, 0.0f, 0.0f};

            const Vector<Vec3> path = FindPath({}, to);

            ASSERT_GE(path.size(), 3u) << thickness;
            EXPECT_GT(std::abs(CrossingZ(path, 3.15f)), 3.2f) << thickness;
            EXPECT_TRUE(IsClear(path)) << thickness;
            EXPECT_LE(Across(path.back(), to), kDefaultReach) << thickness;
        }
    }

    TEST_F(PhysicsPath3DTest, PassesADoorwayOfAMetreAndNoneNarrowerThanTheWalker) {
        const auto walls = [](float opening) {
            const float side = 10.0f - 0.5f * opening;
            return Format("{}{}", StaticBox3D("Left", {3.0f, 1.0f, -0.5f * opening - 0.5f * side}, {0.2f, 2.0f, side}),
                          StaticBox3D("Right", {3.0f, 1.0f, 0.5f * opening + 0.5f * side}, {0.2f, 2.0f, side}));
        };
        const Vec3 from{0.0f, 0.0f, 4.0f};
        const Vec3 to{6.0f, 0.0f, -4.0f};

        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(walls(1.0f)));
        const Vector<Vec3> path = FindPath(from, to);
        ASSERT_FALSE(path.empty());
        EXPECT_LT(std::abs(CrossingZ(path, 3.0f)), 0.5f);
        EXPECT_TRUE(IsClear(path));

        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(walls(0.5f)));
        EXPECT_TRUE(FindPath(from, to).empty());
    }

    TEST_F(PhysicsPath3DTest, ThereIsNoneAcrossAGap) {
        const String banks = Format("{}{}", StaticBox3D("Near", {-2.0f, -0.5f, 0.0f}, {6.0f, 1.0f, 6.0f}), StaticBox3D("Far", {6.0f, -0.5f, 0.0f}, {6.0f, 1.0f, 6.0f}));
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, banks)));
        Step();
        EXPECT_TRUE(FindPath({}, {6.0f, 0.0f, 0.0f}).empty());

        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, banks, StaticBox3D("Bridge", {2.0f, -0.5f, 0.0f}, {2.0f, 1.0f, 1.0f}))));
        Step();
        EXPECT_FALSE(FindPath({}, {6.0f, 0.0f, 0.0f}).empty());
    }

    TEST_F(PhysicsPath3DTest, WalksUpAStepUpToStepHeightAndNoHigherOne) {
        const auto platform = [](float height) { return StaticBox3D("Platform", {6.0f, 0.5f * height, 0.0f}, {8.0f, height, 20.0f}); };
        const Vec3 up{5.0f, 0.3f, 0.0f};

        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(platform(0.3f)));
        const Vector<Vec3> path = FindPath({}, up);
        ASSERT_FALSE(path.empty());
        EXPECT_NEAR(path.back().y, 0.3f, kNear);
        // And down again
        EXPECT_FALSE(FindPath(up, {}).empty());

        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(platform(0.6f)));
        EXPECT_TRUE(FindPath({}, {5.0f, 0.6f, 0.0f}).empty());
        EXPECT_TRUE(FindPath({5.0f, 0.6f, 0.0f}, {}).empty());
        PhysicsPathOptions longer;
        longer.stepHeight = 0.7f;
        EXPECT_FALSE(FindPath({}, {5.0f, 0.6f, 0.0f}, longer).empty());
    }

    TEST_F(PhysicsPath3DTest, ClimbsARampUpToMaxSlopeAndNoSteeperOne) {
        // The point of the face that is 2 m high
        const auto target = [](float degrees) { return Vec3{1.0f + 2.0f / std::tan(degrees * 3.14159265f / 180.0f), 2.0f, 0.0f}; };
        PhysicsPathOptions noStep;
        noStep.stepHeight = 0.0f;

        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(RampBox3D("Ramp", 1.0f, 40.0f, 6.0f)));
        for (const Optional<PhysicsPathOptions>& options : {Optional<PhysicsPathOptions>{}, Optional<PhysicsPathOptions>{noStep}}) {
            const Vector<Vec3> path = FindPath({}, target(40.0f), options);
            ASSERT_FALSE(path.empty()) << options.has_value();
            EXPECT_GT(path.back().y, 1.0f) << options.has_value();
        }

        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(RampBox3D("Ramp", 1.0f, 60.0f, 6.0f)));
        EXPECT_TRUE(FindPath({}, target(60.0f)).empty());
        PhysicsPathOptions steeper;
        steeper.maxSlope = 70.0f;
        EXPECT_FALSE(FindPath({}, target(60.0f), steeper).empty());
    }

    TEST_F(PhysicsPath3DTest, ADeckAndTheGroundUnderItAreTwoFloors) {
        // A ramp of 30 degrees up to a deck 2.5 m high from x = 6 to 10
        const float run = 2.5f / std::tan(3.14159265f / 6.0f);
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(Format("{}{}", RampBox3D("Ramp", 6.0f - run, 30.0f, 5.0f), StaticBox3D("Deck", {8.0f, 2.4f, 0.0f}, {4.0f, 0.2f, 4.0f}))));

        const Vector<Vec3> onDeck = FindPath({}, {8.0f, 2.5f, 0.0f});
        ASSERT_FALSE(onDeck.empty());
        EXPECT_NEAR(onDeck.back().y, 2.5f, kNear);
        EXPECT_LE(Across(onDeck.back(), {8.0f, 2.5f, 0.0f}), kDefaultReach);

        const Vector<Vec3> under = FindPath({}, {8.0f, 0.0f, 0.0f});
        ASSERT_FALSE(under.empty());
        for (const Vec3& point : under) {
            EXPECT_NEAR(point.y, 0.0f, kNear);
        }
        EXPECT_LE(Across(under.back(), {8.0f, 0.0f, 0.0f}), kDefaultReach);
    }

    TEST_F(PhysicsPath3DTest, WalksTerrainAndGoesByThePassOfARidge) {
        constexpr uint32_t kSide = 17;
        ASSERT_NO_FATAL_FAILURE(Load(Format(R"({}<node name="Land"><components><component type="TransformComponent"/><component type="RigidBodyComponent" bodyType="Static"/>
            <component type="TerrainComponent"><size x="16" y="16"/></component><component type="TerrainColliderComponent"/></components></node>)",
                                            kWorld3D)));
        // A ridge along x = 0 that ends at z = 3, and a hillside of 0.4 m a metre from x = 2
        Vector<float> samples;
        for (uint32_t row = 0; row < kSide; ++row) {
            for (uint32_t column = 0; column < kSide; ++column) {
                const float hill = column > 10 ? 0.4f * static_cast<float>(column - 10) : 0.0f;
                samples.push_back(column == 8 && row <= 11 ? 3.0f : hill);
            }
        }
        ASSERT_TRUE(Component<TerrainComponent>("Land").SetHeights(std::move(samples), kSide).has_value());
        Step();

        const Vec3 to{5.0f, 1.2f, -3.0f};
        const Vector<Vec3> path = FindPath({-5.0f, 0.0f, -3.0f}, to);

        ASSERT_FALSE(path.empty());
        EXPECT_GT(CrossingZ(path, 0.0f), 3.0f);
        EXPECT_GT(path.back().y, 0.7f);
        EXPECT_LE(Across(path.back(), to), kDefaultReach);
    }

    TEST_F(PhysicsPath3DTest, DynamicBodiesCharactersAndSensorsAreNotInTheWay) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(R"(
<node name="Crate"><components><component type="TransformComponent" x="2" y="1"/><component type="RigidBodyComponent"/><component type="BoxColliderComponent"><size x="1" y="2" z="4"/></component></components></node>
<node name="Other"><components><component type="TransformComponent" x="4" y="0.9"/><component type="CharacterControllerComponent"/><component type="CapsuleColliderComponent" radius="0.3" height="1.8"/></components></node>
<node name="Zone"><components><component type="TransformComponent" x="5" y="1"/><component type="RigidBodyComponent" bodyType="Static"/><component type="BoxColliderComponent" sensor="true"><size x="1" y="2" z="4"/></component></components></node>)"));

        EXPECT_EQ(FindPath({}, {6.0f, 0.0f, 0.0f}).size(), 2u);
    }

    TEST_F(PhysicsPath3DTest, MeetsOnlyTheCollidersOfTheLayersAsked) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(StaticBox3D("Wall", {3.0f, 1.0f, 0.0f}, {0.2f, 2.0f, 6.0f}, R"(collisionLayer="Ghost")")));
        PhysicsPathOptions ground;
        ground.layers = {"Default"_intern};

        EXPECT_GE(FindPath({}, {6.0f, 0.0f, 0.0f}).size(), 3u);
        EXPECT_EQ(FindPath({}, {6.0f, 0.0f, 0.0f}, ground).size(), 2u);
    }

    TEST_F(PhysicsPath3DTest, ATargetInsideAStaticBoxIsReachedWhenTheReachCoversIt) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor(StaticBox3D("Shop", {5.0f, 1.0f, 0.0f}, {2.0f, 2.0f, 2.0f})));
        const Vec3 inside{5.0f, 0.0f, 0.0f};
        EXPECT_TRUE(FindPath({}, inside).empty());

        PhysicsPathOptions far;
        far.reach = 1.6f;
        const Vector<Vec3> path = FindPath({}, inside, far);

        ASSERT_FALSE(path.empty());
        EXPECT_LE(Across(path.back(), inside), far.reach);
        EXPECT_GT(Across(path.back(), inside), 1.3f - kNear);
    }

    TEST_F(PhysicsPath3DTest, AReachShorterThanTheGridEndsAtTheTargetItself) {
        ASSERT_NO_FATAL_FAILURE(LoadOnFloor({}));
        PhysicsPathOptions exact;
        exact.reach = 0.01f;
        const Vec3 to{3.14f, 0.0f, 1.59f};

        const Vector<Vec3> path = FindPath({}, to, exact);

        ASSERT_FALSE(path.empty());
        EXPECT_LE(Across(path.back(), to), exact.reach);
    }

    TEST_F(PhysicsPath3DTest, ThereIsNoneBeforeTheFirstStepWithoutGroundOrForNumbersThatCannotBeUsed) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, ContactFloor3D())));
        const Vec3 to{3.0f, 0.0f, 0.0f};
        EXPECT_TRUE(FindPath({}, to).empty());
        Step();
        ASSERT_FALSE(FindPath({}, to).empty());

        EXPECT_TRUE(FindPath({0.0f, 30.0f, 0.0f}, to).empty());
        constexpr float kNone = std::numeric_limits<float>::quiet_NaN();
        constexpr float kEndless = std::numeric_limits<float>::infinity();
        EXPECT_TRUE(FindPath({kNone, 0.0f, 0.0f}, to).empty());
        EXPECT_TRUE(FindPath({}, {kEndless, 0.0f, 0.0f}).empty());
        EXPECT_TRUE(FindPath({}, {1.0e30f, 0.0f, 0.0f}).empty());
        for (float PhysicsPathOptions::* const field :
             {&PhysicsPathOptions::radius, &PhysicsPathOptions::height, &PhysicsPathOptions::stepHeight, &PhysicsPathOptions::maxSlope, &PhysicsPathOptions::reach, &PhysicsPathOptions::cellSize}) {
            for (const float value : {kNone, kEndless, -1.0f, 1.0e30f}) {
                PhysicsPathOptions options;
                options.*field = value;
                EXPECT_TRUE(FindPath({}, to, options).empty()) << value;
            }
        }
    }

    namespace {

        class PhysicsPath3DScriptTest : public ScriptSceneTest {
        protected:
            PhysicsPath3DScriptTest() : ScriptSceneTest("physics_path_3d") {}
        };

    }  // namespace

    TEST_F(PhysicsPath3DScriptTest, AScriptFindsAPathAsAListOfPoints) {
        WriteScript("path.luau", R"(
function S:update()
    self.frames = (self.frames or 0) + 1
    if self.frames ~= 2 then return end
    local world = self:sceneSystem("PhysicsWorld3D")
    local path = world:FindPath(vector.create(0, 0, 0), vector.create(4, 0, 0))
    self:note(string.format("%d %s %s", #path, typeof(path[1]), tostring(math.abs(path[1].y) < 0.05)))
    self:note(tostring(#world:FindPath(vector.create(0, 0, 0), vector.create(4, 0, 0), { radius = 0.2, reach = 2.0 })))
    self:note(tostring(#world:FindPath(vector.create(0, 0, 0), vector.create(40, 0, 0))))
end)");
        Load(Format("{}{}{}", kWorld3D, ContactFloor3D(), ScriptNode("Actor", "path.luau")));

        Frame();
        Frame();

        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "2 vector true 2 0");
    }

}  // namespace BECore::Tests
