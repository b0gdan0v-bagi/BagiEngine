// Pieces of a streamed world with ground: its height map, material and texture are there before the piece goes in, and its collider follows

#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <BECore/WorldStreamingFixture.h>
#include <Common/EvictProbe.h>
#include <Common/HeldWorkers.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/ResourceDrain.h>
#include <Physics/Components/TerrainColliderComponent.h>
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
                _held.reset();
                WorldStreamingFixture::TearDown();
                CoreManager::GetRendererManager().SetRenderer({});
                ResourceManager& resources = CoreManager::GetResourceManager();
                EXPECT_TRUE(Drain(resources));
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

            /// A renderer with a GPU device, and a world with a camera beside it
            void LoadSeenWorld() {
                _renderer = New<RecordingRenderer>();
                _device = New<RecordingGpuDevice>();
                _renderer->SetGpuDevice(_device);
                CoreManager::GetRendererManager().SetRenderer(_renderer);
                LoadWorld(0.0f, R"(<node name="Eye"><components><component type="TransformComponent" y="5"/><component type="Camera3DComponent"/></components></node>)");
            }

            /// The node file `world_far_land`: ground of 4 x 4 chunks on a child far from the place of the piece, so that the camera asks levels
            /// of it that it would not ask at the place
            void WriteFarLand() const {
                WriteBytes(_dir / "wide.r16", MakeFlatHeightMap(17, kHeight / 10.0f));
                WriteFile(_dir / "nodes/world_far_land.xml",
                          Format(R"(<node contentVersion="{}" name="Cell"><components><component type="TransformComponent" scaleX="1"/></components>)"
                                 R"(<children><node name="Ground"><components><component type="TransformComponent" z="-40"/>)"
                                 R"(<component type="TerrainComponent" heightMap="world_streaming/wide.r16" maxHeight="10" chunkCells="4" lodDistance="10"><size x="16" y="16"/></component>)"
                                 R"(</components></node></children></node>)",
                                 kContentVersion));
            }

            /// Frames until the height map is there and the ground made of it is on its way, on a pool that is held from then on
            void HoldGround() {
                ASSERT_TRUE(WaitUntil([&] {
                    _held.emplace(*TaskManager::GetInstance().GetThreadPool(), true);
                    Frame();
                    if (Cached("world_streaming/wide.r16")) {
                        return true;
                    }
                    _held.reset();
                    return false;
                }));
                for (int i = 0; i < 3; ++i) {
                    Frame();
                }
            }

            const Vector<MeshInstance>& Draw() {
                SceneSpatialSystem& spatial = Main().GetOrMakeSystem<SceneSpatialSystem>();
                spatial.Fill(*_renderer);
                return spatial.GetFilledScene().instances;
            }

            IntrusivePtr<RecordingRenderer> _renderer;
            IntrusivePtr<RecordingGpuDevice> _device;
            Optional<HeldWorkers> _held;

        private:
            EvictProbeSprite _ground{"WorldGround"};
        };

        constexpr size_t kFarLandChunks = 16;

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

    TEST_F(WorldStreamingTerrainTest, APieceGoesInWithTheShapeOfItsColliderForTheNextStepToTake) {
        LoadWorld(0.0f, kWorld3D);
        Add(kPlace, "nodes/world_land");

        Settle();
        ASSERT_EQ(Pieces(), "Cell 0");
        const TerrainColliderComponent& collider = Require(Node("Cell 0").GetComponent<TerrainColliderComponent>());
        EXPECT_TRUE(collider.GetTerrainAhead());
        EXPECT_FALSE(RayHeight().has_value()) << "no step has been over it yet";

        Frame();
        EXPECT_FALSE(collider.GetTerrainAhead());
        ExpectSolidGround(kHeight);
    }

    TEST_F(WorldStreamingTerrainTest, APieceWaitsForItsGroundAndItsFirstDrawMakesNoMesh) {
        WriteFarLand();
        LoadSeenWorld();
        Add(kPlace, "nodes/world_far_land");

        ASSERT_NO_FATAL_FAILURE(HoldGround());
        EXPECT_EQ(Pieces(), "") << "the ground is held, and the frames did not wait for it";
        EXPECT_EQ(World().GetPendingCount(), 1);

        _held.reset();
        Settle();
        ASSERT_EQ(Pieces(), "Cell 0");
        EXPECT_EQ(_loadsInScene, 0u);
        EXPECT_EQ(_device->buffersCreated, 2 * kFarLandChunks) << "a vertex and an index buffer a chunk, before the first draw";
        EXPECT_EQ(Draw().size(), kFarLandChunks);

        // A level the camera asks where the tile really stands, and that was not prepared, would come now
        {
            HeldWorkers idle(*TaskManager::GetInstance().GetThreadPool(), true);
        }
        Frame();
        EXPECT_EQ(Draw().size(), kFarLandChunks);
        EXPECT_EQ(_device->buffersCreated, 2 * kFarLandChunks);
    }

    TEST_F(WorldStreamingTerrainTest, APieceDroppedWhileItsGroundIsMadeReleasesItsHeightMapAndUploadsNothing) {
        WriteFarLand();
        LoadSeenWorld();
        Add(kPlace, "nodes/world_far_land");
        ASSERT_NO_FATAL_FAILURE(HoldGround());

        MoveFocus(static_cast<float>(kApart));
        Frame();
        Frame();
        EXPECT_FALSE(Cached("world_streaming/wide.r16")) << "the build that waits for a worker does not hold it";

        _held.reset();
        SettleAndStep();
        EXPECT_EQ(Pieces(), "");
        EXPECT_EQ(_device->buffersCreated, 0u);
    }

    TEST_F(WorldStreamingTerrainTest, LoadNowAndTheManualClockShowTheGroundInTheSameCall) {
        WriteFarLand();
        LoadSeenWorld();
        Add(kPlace, "nodes/world_far_land");
        HeldWorkers held(*TaskManager::GetInstance().GetThreadPool(), true);

        World().LoadNow();
        EXPECT_EQ(Pieces(), "Cell 0");
        EXPECT_EQ(Draw().size(), kFarLandChunks);

        CoreManager::GetControlService().SetManualClock(true);
        Add(0.0, "nodes/world_far_land");
        Frame();
        EXPECT_EQ(Pieces(), "Cell 0, Cell 1");
        EXPECT_EQ(Draw().size(), 2 * kFarLandChunks);
    }

}  // namespace BECore::Tests
