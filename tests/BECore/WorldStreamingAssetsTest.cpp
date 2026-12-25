// The assets of the pieces of a streamed world: there before a piece goes in, released after it left, bounded by a budget

#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/WorldStreamingFixture.h>
#include <Common/EvictProbe.h>
#include <Common/GlbBuilder.h>
#include <Common/HeldWorkers.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <TaskSystem/TaskManager.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// Little-endian, as the formats are
        void AppendNumber(Vector<uint8_t>& out, uint32_t value, int bytes) {
            for (int i = 0; i < bytes; ++i) {
                out.push_back(static_cast<uint8_t>(value >> (8 * i)));
            }
        }

        /// A mono 16-bit `.wav` of @p samples silent samples
        Vector<uint8_t> MakeSilence(uint32_t samples) {
            constexpr uint32_t kRate = 44100;
            constexpr uint32_t kSampleBytes = 2;
            const uint32_t dataBytes = samples * kSampleBytes;
            Vector<uint8_t> file;
            const auto tag = [&file](StringView name) { file.insert(file.end(), name.begin(), name.end()); };
            tag("RIFF");
            AppendNumber(file, 36 + dataBytes, 4);
            tag("WAVE");
            tag("fmt ");
            AppendNumber(file, 16, 4);
            AppendNumber(file, 1, 2);  // PCM
            AppendNumber(file, 1, 2);  // mono
            AppendNumber(file, kRate, 4);
            AppendNumber(file, kRate * kSampleBytes, 4);
            AppendNumber(file, kSampleBytes, 2);
            AppendNumber(file, kSampleBytes * 8, 2);
            tag("data");
            AppendNumber(file, dataBytes, 4);
            file.insert(file.end(), dataBytes, uint8_t{0});
            return file;
        }

        void WriteBytes(const Path& path, const Vector<uint8_t>& bytes) {
            WriteFile(path, StringView(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        }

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

                GlbBuilder builder;
                const uint32_t corners = builder.Accessor<float>("VEC3", {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f});
                const uint32_t indices = builder.Accessor<uint16_t>("SCALAR", {0, 1, 2, 0, 3, 1, 0, 2, 3, 1, 3, 2});
                const Vector<uint8_t> glb = builder.Build(Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}},"indices":{}}}]}}],"nodes":[{{"mesh":0}}])", corners, indices));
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

}  // namespace BECore::Tests
