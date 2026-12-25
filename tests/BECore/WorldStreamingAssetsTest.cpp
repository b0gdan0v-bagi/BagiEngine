// The assets of the pieces of a streamed world: there before a piece goes in, released after it left, bounded by a budget

#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/WorldStreamingFixture.h>
#include <Common/EvictProbe.h>
#include <Common/HeldWorkers.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>
#include <Physics/PhysicsWorld3D.h>
#include <TaskSystem/TaskManager.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kModel = "world_streaming/cell.glb";
        constexpr StringView kHull = "world_streaming/hull.glb";
        constexpr StringView kMaterial = "world_streaming/skin.material.xml";
        constexpr StringView kSkinTexture = "evictprobe/WorldSkin.evictprobe";
        constexpr StringView kSpriteTexture = "evictprobe/WorldSprite.evictprobe";
        constexpr StringView kClipA = "world_streaming/a.wav";
        constexpr StringView kClipB = "world_streaming/b.wav";
        constexpr StringView kClipC = "world_streaming/c.wav";

        /// The piece `rich` uses every kind of asset, `plain` shares its model and nothing else; `a`, `b`, `c` hold a clip each, of one size
        class WorldStreamingAssetsTest : public WorldStreamingFixture {
        protected:
            /// Of a float each in the clip: a budget of 0.9 MB takes two of the clips and not three
            static constexpr uint32_t kClipSamples = 100000;

            void SetUp() override {
#if BE_SINGLE_THREAD
                GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
                WorldStreamingFixture::SetUp();
                CoreManager::GetResourceManager().ClearCache();

                const Vector<uint8_t> glb = MakeTetrahedronGlb();
                WriteBytes(_dir / "cell.glb", glb);
                WriteBytes(_dir / "hull.glb", glb);
                WriteFile(_dir / "skin.material.xml", R"(<Material><textures><item name="baseColor" spriteId="WorldSkin"/></textures></Material>)");
                const Vector<uint8_t> clip = MakeSilence(kClipSamples);
                WriteBytes(_dir / "a.wav", clip);
                WriteBytes(_dir / "b.wav", clip);
                WriteBytes(_dir / "c.wav", clip);

                const String model = Format(R"(<component type="ModelRendererComponent" model="{}" materialPath="{}"/>)", kModel, kMaterial);
                WritePiece("world_rich", Format(R"(<component type="TransformComponent"/>{}<component type="SpriteRendererComponent" spriteId="WorldSprite"/>)"
                                                R"(<component type="AudioSourceComponent" clip="{}"/><component type="ConvexHullColliderComponent" model="{}"/>)",
                                                model, kClipA, kHull));
                WritePiece("world_plain",
                           Format(R"(<component type="TransformComponent"/><component type="ModelRendererComponent" model="{}"/><component type="AudioSourceComponent" clip="{}"/>)", kModel, kClipB));
                for (const StringView name : {StringView("a"), StringView("b"), StringView("c")}) {
                    WritePiece(Format("world_{}", name), Format(R"(<component type="AudioSourceComponent" clip="world_streaming/{}.wav"/>)", name));
                }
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

            static bool Cached(StringView path) {
                return CoreManager::GetResourceManager().GetCache().Contains(PoolString::Intern(path));
            }

            /// Prepare() as the first draw of a model does it: the material then holds its textures itself
            static void PrepareMaterial() {
                const ResourceHandle<MaterialResource> material = CoreManager::GetResourceManager().Load<MaterialResource>(kMaterial);
                ASSERT_TRUE(material);
                material->Prepare();
            }

            /// Frames until the world is settled and what it released is freed
            void SettleAndFree() {
                Settle();
                Frame();
            }

        private:
            EvictProbeSprite _sprite{"WorldSprite"};
            EvictProbeSprite _skin{"WorldSkin"};
        };

    }  // namespace

    TEST_F(WorldStreamingAssetsTest, APieceGoesInWithItsAssetsThereAndTheSceneLoadsNone) {
        LoadWorld();
        Add(0.0, "nodes/world_rich");
        const uint64_t loads = CountLoads();

        Settle();
        Frame();

        ASSERT_EQ(Pieces(), "Cell 0");
        EXPECT_EQ(_loadsInScene, 0u);
        EXPECT_EQ(CountLoads() - loads, 6u);
        for (const StringView path : {kModel, kHull, kMaterial, kSkinTexture, kSpriteTexture, kClipA}) {
            EXPECT_TRUE(Cached(path)) << path.data();
        }
        PrepareMaterial();
        EXPECT_EQ(CountLoads() - loads, 6u) << "the texture of the material was there before the first draw";
    }

    TEST_F(WorldStreamingAssetsTest, ADroppedPieceReleasesWhatNothingElseHolds) {
        LoadWorld();
        Add(0.0, "nodes/world_plain");
        Add(8.0, "nodes/world_rich");
        Settle();
        ASSERT_EQ(World().GetLoadedCount(), 2);
        PrepareMaterial();

        MoveFocus(-12.0f);
        SettleAndFree();

        ASSERT_EQ(Pieces(), "Cell 0");
        for (const StringView path : {kHull, kMaterial, kSkinTexture, kSpriteTexture, kClipA}) {
            EXPECT_FALSE(Cached(path)) << path.data();
        }
        EXPECT_TRUE(Cached(kModel)) << "the piece that stays holds it";
        EXPECT_TRUE(Cached(kClipB));

        World().ClearPieces();
        SettleAndFree();
        EXPECT_FALSE(Cached(kModel)) << "a replaced list releases too";
        EXPECT_FALSE(Cached(kClipB));
    }

    TEST_F(WorldStreamingAssetsTest, AColliderShapeCookedFromADroppedPiecesModelDoesNotKeepIt) {
        WritePiece("world_solid",
                   Format(R"(<component type="TransformComponent"/><component type="RigidBodyComponent" bodyType="Static"/><component type="ConvexHullColliderComponent" model="{}"/>)", kHull));
        LoadWorld(0.0f, R"(<node name="World3D"><components><component type="PhysicsWorld3DComponent"/></components></node>)");
        Add(0.0, "nodes/world_solid");
        SettleAndFree();
        const PhysicsWorld3D& physics = Require(Root().TryGetScene()).GetOrMakeSystem<PhysicsWorld3D>();
        for (int i = 0; i < 3; ++i) {
            Frame();
        }
        ASSERT_EQ(physics.GetState().modelShapes.GetCookCount(), 1u);

        MoveFocus(static_cast<float>(kApart));
        SettleAndFree();

        ASSERT_EQ(Pieces(), "");
        EXPECT_FALSE(Cached(kHull));
    }

    TEST_F(WorldStreamingAssetsTest, APieceDroppedWhileItsAssetsAreOnTheWayNeverGoesIn) {
        LoadWorld();
        Add(0.0, "nodes/world_rich");
        ResourceManager& resources = CoreManager::GetResourceManager();
        ASSERT_TRUE(WaitUntil([&] {
            Frame();
            return resources.GetPendingCount() > 0;
        }));
        ASSERT_EQ(World().GetPendingCount(), 1);

        MoveFocus(static_cast<float>(kApart));
        ScriptSceneTest::Frame();  // no delivery first, so the assets are still on the way
        Settle();
        ASSERT_TRUE(WaitUntil([&] {
            Frame();
            return resources.GetPendingCount() == 0;
        }));

        EXPECT_EQ(Pieces(), "");
        for (const StringView path : {kModel, kHull, kMaterial, kSpriteTexture, kClipA}) {
            EXPECT_FALSE(Cached(path)) << path.data();
        }
    }

    TEST_F(WorldStreamingAssetsTest, LoadNowDoesNotWaitForWhatIsOnTheWay) {
        LoadWorld();
        Add(0.0, "nodes/world_rich");
        ResourceManager& resources = CoreManager::GetResourceManager();
        ASSERT_TRUE(WaitUntil([&] {
            Frame();
            return resources.GetPendingCount() > 0;
        }));

        World().LoadNow();

        ASSERT_EQ(Pieces(), "Cell 0");
        const uint64_t loads = CountLoads();
        PrepareMaterial();
        EXPECT_EQ(CountLoads(), loads);

        MoveFocus(static_cast<float>(kApart));
        SettleAndFree();
        ASSERT_TRUE(WaitUntil([&] {
            Frame();
            return resources.GetPendingCount() == 0;
        }));
        for (const StringView path : {kModel, kHull, kMaterial, kSkinTexture, kSpriteTexture, kClipA}) {
            EXPECT_FALSE(Cached(path)) << path.data();
        }
    }

    TEST_F(WorldStreamingAssetsTest, AnAssetThatFailsDoesNotStopThePiece) {
        WritePiece("world_mute", R"(<component type="AudioSourceComponent" clip="world_streaming/absent.wav"/>)");
        LoadWorld();
        Add(0.0, "nodes/world_mute");
        LogRecorder log;

        Settle();
        LogEvent::Flush();

        EXPECT_EQ(Pieces(), "Cell 0");
        EXPECT_GE(log.Count(LogLevel::Error, {"absent.wav"}), 1u);
    }

    TEST_F(WorldStreamingAssetsTest, ABudgetLeavesOutTheFarthestAndStaysPutWhileTheFocusStands) {
        LoadWorld(0.0f, {}, R"(budgetMB="0.9")");
        Add(0.0, "nodes/world_a");
        Add(4.0, "nodes/world_b");
        Add(8.0, "nodes/world_c");

        SettleAndFree();
        ASSERT_EQ(Pieces(), "Cell 0, Cell 1");
        EXPECT_FALSE(Cached(kClipC));
        const uint64_t loads = CountLoads();
        const uint64_t first = Node("Cell 0").GetRuntimeId();

        for (const float focus : {0.0f, 1.5f, 0.0f, 1.5f, 0.0f}) {
            MoveFocus(focus);
            for (int i = 0; i < 3; ++i) {
                Frame();
            }
        }
        EXPECT_EQ(CountLoads(), loads) << "a piece that was left out is not loaded again";
        EXPECT_EQ(Node("Cell 0").GetRuntimeId(), first);
        EXPECT_TRUE(World().IsSettled());

        MoveFocus(8.0f);
        SettleAndFree();
        EXPECT_EQ(Pieces(), "Cell 1, Cell 2");
        EXPECT_FALSE(Cached(kClipA));
        EXPECT_EQ(_loadsInScene, 0u);
    }

    TEST_F(WorldStreamingAssetsTest, APieceThatIsReadyDoesNotWaitForANearerOne) {
        LoadWorld();
        Add(0.0, "nodes/world_a");
        Add(4.0, "nodes/world_bare");

        // No delivery of resources, so the clip of the nearer piece stays on the way
        ASSERT_TRUE(WaitUntil([&] {
            ScriptSceneTest::Frame();
            return FindNodeBelow(Root(), "Cell 1") != nullptr;
        }));
        ASSERT_EQ(Pieces(), "Cell 1");

        Settle();
        EXPECT_EQ(Pieces(), "Cell 0, Cell 1");
    }

}  // namespace BECore::Tests
