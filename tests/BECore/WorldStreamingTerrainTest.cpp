// Pieces of a streamed world with ground: its height map, material and texture are there before the piece goes in, and its collider follows

#include <BECore/Logger/LogEvent.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <BECore/WorldStreamingFixture.h>
#include <Common/EvictProbe.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Physics/PhysicsWorld3D.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kMap = "world_streaming/land.r16";
        constexpr StringView kMaterial = "world_streaming/ground.material.xml";
        constexpr StringView kTexture = "evictprobe/WorldGround.evictprobe";

        constexpr double kPlace = 6.0;   // of the piece along X, off the zero so that a ground left there is told apart
        constexpr float kHeight = 4.0f;  // of the flat ground of the height map, between heights of 0 and 10
        constexpr float kTolerance = 0.01f;

        constexpr StringView kWorld3D = R"(<node name="World3D"><components><component type="PhysicsWorld3DComponent"/></components></node>)";

        class WorldStreamingTerrainTest : public WorldStreamingFixture {
        protected:
            void SetUp() override {
#if BE_SINGLE_THREAD
                GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
                WorldStreamingFixture::SetUp();
                CoreManager::GetResourceManager().ClearCache();

                WriteBytes(_dir / "land.r16", MakeFlatHeightMap(3, kHeight / 10.0f));
                WriteFile(_dir / "ground.material.xml", R"(<Material><textures><item name="baseColor" spriteId="WorldGround"/></textures></Material>)");
                WriteLand("world_land", Format(R"(heightMap="{}")", kMap), Format(R"(<material materialPath="{}"/>)", kMaterial));
            }

            void TearDown() override {
                if (IsSkipped()) {
                    return;
                }
                WorldStreamingFixture::TearDown();
                ResourceManager& resources = CoreManager::GetResourceManager();
                EXPECT_TRUE(WaitUntil([&resources] {
                    resources.Update();
                    return resources.GetPendingCount() == 0;
                }));
                resources.ClearCache();
            }

            /// A piece of 4 x 4 metres of solid ground, its terrain with the attributes @p terrain and the children @p children
            void WriteLand(StringView name, StringView terrain, StringView children = {}) const {
                WritePiece(name, Format(R"(<component type="TransformComponent"/><component type="RigidBodyComponent" bodyType="Static"/>)"
                                        R"(<component type="TerrainComponent" {} maxHeight="10"><size x="4" y="4"/>{}</component><component type="TerrainColliderComponent"/>)",
                                        terrain, children));
            }

            Scene& Main() {
                return Require(Root().TryGetScene());
            }

            /// The height a ray from above hits at the middle of the piece; nothing without a collider there
            Optional<float> RayHeight() {
                const PhysicsWorld3D& physics = Main().GetOrMakeSystem<PhysicsWorld3D>();
                const auto x = static_cast<float>(kPlace);
                const Optional<PhysicsQueryHit> hit = physics.RayCast({x, 100.0f, 0.0f}, {x, -100.0f, 0.0f});
                return hit ? Optional<float>(hit->point.y) : std::nullopt;
            }

            /// The ground and the collider of the piece stand at @p height
            void ExpectSolidGround(float height) {
                const auto x = static_cast<float>(kPlace);
                EXPECT_NEAR(Require(FindTerrainHeight(Main(), x, 0.0f)), height, kTolerance);
                EXPECT_NEAR(Require(RayHeight()), height, kTolerance);
            }

            /// Frames until the world is settled, and one more: it frees what was released and steps over what went in
            void SettleAndStep() {
                Settle();
                Frame();
            }

            static bool Cached(StringView path) {
                return CoreManager::GetResourceManager().GetCache().Contains(PoolString::Intern(path));
            }

        private:
            EvictProbeSprite _ground{"WorldGround"};
        };

    }  // namespace

    TEST_F(WorldStreamingTerrainTest, APieceGoesInWithItsGroundThereAndTheSceneLoadsNothing) {
        LoadWorld(0.0f, kWorld3D);
        Add(kPlace, "nodes/world_land");

        SettleAndStep();

        ASSERT_EQ(Pieces(), "Cell 0");
        EXPECT_EQ(_loadsInScene, 0u);
        for (const StringView path : {kMap, kMaterial, kTexture}) {
            EXPECT_TRUE(Cached(path)) << path.data();
        }
        ExpectSolidGround(kHeight);
    }

    TEST_F(WorldStreamingTerrainTest, ADroppedPieceReleasesItsHeightMapAndComesBackWithIt) {
        LoadWorld(0.0f, kWorld3D);
        Add(kPlace, "nodes/world_land");
        SettleAndStep();
        ASSERT_EQ(Pieces(), "Cell 0");

        MoveFocus(static_cast<float>(kApart));
        SettleAndStep();
        ASSERT_EQ(Pieces(), "");
        EXPECT_FALSE(Cached(kMap));
        EXPECT_FALSE(RayHeight().has_value());

        MoveFocus(0.0f);
        SettleAndStep();
        ASSERT_EQ(Pieces(), "Cell 0");
        EXPECT_EQ(_loadsInScene, 0u);
        ExpectSolidGround(kHeight);
    }

    TEST_F(WorldStreamingTerrainTest, TheHeightMapsCountAgainstTheBudget) {
        // Half a megabyte each
        constexpr uint32_t kLargeSide = 513;
        for (const StringView name : {StringView("near"), StringView("far")}) {
            WriteBytes(_dir / Format("{}.r16", name), MakeFlatHeightMap(kLargeSide, kHeight / 10.0f));
            WriteLand(Format("world_{}", name), Format(R"(heightMap="world_streaming/{}.r16")", name));
        }
        LoadWorld(0.0f, {}, R"(budgetMB="0.9")");
        Add(0.0, "nodes/world_near");
        Add(4.0, "nodes/world_far");

        SettleAndStep();

        EXPECT_EQ(Pieces(), "Cell 0");
        EXPECT_FALSE(Cached("world_streaming/far.r16"));
    }

    TEST_F(WorldStreamingTerrainTest, ATerrainWithoutAHeightMapGoesInAndTakesGeneratedGround) {
        WriteLand("world_bare_land", {});
        LoadWorld(0.0f, kWorld3D);
        Add(kPlace, "nodes/world_bare_land");
        LogRecorder log;

        SettleAndStep();
        LogEvent::Flush();

        ASSERT_EQ(Pieces(), "Cell 0");
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
        EXPECT_FALSE(RayHeight().has_value());

        ASSERT_TRUE(Require(Node("Cell 0").GetComponent<TerrainComponent>()).SetHeights(Vector<float>(9, 3.0f), 3).has_value());
        Frame();
        ExpectSolidGround(3.0f);
    }

}  // namespace BECore::Tests
