// Pieces of a streamed world whose files a web page does not carry: downloaded before they are read and shown, released after they left

#include <BECore/FakeRemoteBackend.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <BECore/WorldStreamingFixture.h>
#include <Common/EvictProbe.h>
#include <Common/HeldWorkers.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <TaskSystem/TaskManager.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kProbe = "config/streamed/probe.xml";
        constexpr StringView kPart = "config/streamed/part.xml";
        constexpr StringView kSkinned = "config/streamed/skinned.xml";
        constexpr StringView kLand = "config/streamed/land.xml";
        constexpr StringView kHeightMap = "assets/streamed/land.r16";
        constexpr StringView kClip = "assets/streamed/a.wav";
        constexpr StringView kModel = "assets/streamed/cell.glb";
        constexpr StringView kMaterial = "assets/streamed/skin.material.xml";
        constexpr StringView kTexture = "evictprobe/WorldSkin.evictprobe";

        constexpr int kSmallPieces = 6;

        /// The piece `probe` nests `part`, which holds a clip; `skinned` draws a model with a material that names a texture; `land` is a terrain with a
        /// height map. All of them are files of the server, which the backend delivers when the case says so
        class WorldStreamingDownloadTest : public WorldStreamingFixture {
        protected:
            void SetUp() override {
#if BE_SINGLE_THREAD
                GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
                WorldStreamingFixture::SetUp();
                CoreManager::GetResourceManager().ClearCache();
                const auto layers = CoreManager::GetFileSystem().GetMountLayers("assets"_intern);
                _assetLayers.assign(layers.begin(), layers.end());

                const Path page = _dir / "page";
                String nodes = R"(<node ref="streamed/probe"><file path="config/streamed/probe.xml"/><file path="config/streamed/part.xml"/></node>)"
                               R"(<node ref="streamed/skinned"><file path="config/streamed/skinned.xml"/></node>)"
                               R"(<node ref="streamed/land"><file path="config/streamed/land.xml"/></node>)";
                String files;
                for (int i = 0; i < kSmallPieces; ++i) {
                    const String path = Format("config/streamed/p{}.xml", i);
                    files += Format(R"(<file path="{}" root="{}" url="u" size="1"/>)", path, page.View());
                    nodes += Format(R"(<node ref="streamed/p{}"><file path="{}"/></node>)", i, path);
                }
                const String index = MakeStreamedIndex(page, {kProbe, kPart, kSkinned, kLand, kHeightMap, kClip, kModel, kMaterial, kTexture}, Format("{}{}", files, nodes));

                auto content = MakeUnique<RemoteContent>();
                const auto loaded = content->LoadIndex(StringView(index.data(), index.size()));
                ASSERT_TRUE(loaded) << loaded.error().c_str();
                auto backend = MakeUnique<FakeRemoteBackend>();
                _backend = backend.get();
                content->SetBackend(eastl::move(backend));
                _previous = EngineEnvironment::UseRemoteContent(eastl::move(content));
                ASSERT_TRUE(CoreManager::GetFileSystem().Mount("config"_intern, page / "config"));
                ASSERT_TRUE(CoreManager::GetFileSystem().Mount("assets"_intern, page / "assets"));

                Serve(kProbe, NodeText("Probe", R"(<component type="TransformComponent"/>)", R"(<node ref="streamed/part"/>)"));
                Serve(kPart, NodeText("Part", Format(R"(<component type="AudioSourceComponent" clip="{}"/>)", kClip)));
                Serve(kSkinned, NodeText("Skinned", Format(R"(<component type="TransformComponent"/><component type="ModelRendererComponent" model="{}" materialPath="{}"/>)", kModel, kMaterial)));
                Serve(kLand, NodeText("Land",
                                      Format(R"(<component type="TransformComponent"/><component type="TerrainComponent" heightMap="{}" maxHeight="10"><size x="4" y="4"/></component>)", kHeightMap)));
                _backend->Serve(kHeightMap, MakeFlatHeightMap(3, 0.4f));
                for (int i = 0; i < kSmallPieces; ++i) {
                    Serve(Format("config/streamed/p{}.xml", i), NodeText("Small", ""));
                }
                _backend->Serve(kClip, MakeSilence(100));
                _backend->Serve(kModel, MakeTetrahedronGlb());
                Serve(kMaterial, R"(<Material><textures><item name="baseColor" spriteId="WorldSkin"/></textures></Material>)");
            }

            void TearDown() override {
                if (IsSkipped()) {
                    return;
                }
                WorldStreamingFixture::TearDown();  // the scene and its holds go first
                CoreManager::GetFileSystem().Unmount("assets"_intern);
                for (const Path& layer : _assetLayers) {
                    CoreManager::GetFileSystem().Mount("assets"_intern, layer);
                }
                ResourceManager& resources = CoreManager::GetResourceManager();
                EXPECT_TRUE(WaitUntil([&resources] {
                    resources.Update();
                    return resources.GetPendingCount() == 0;
                }));
                resources.ClearCache();
                EngineEnvironment::UseRemoteContent(eastl::move(_previous));
            }

            static String NodeText(StringView name, StringView components, StringView children = {}) {
                return Format(R"(<node contentVersion="{}" name="{}"><components>{}</components><children>{}</children></node>)", kContentVersion, name, components, children);
            }

            void Serve(StringView path, StringView text) {
                _backend->Serve(path, Vector<uint8_t>(text.begin(), text.end()));
            }

            static bool Cached(StringView path) {
                return CoreManager::GetResourceManager().GetCache().Contains(PoolString::Intern(path));
            }

            /// Frames until @p name was asked for
            void WaitForStart(StringView name) {
                EXPECT_TRUE(WaitUntil([&] {
                    Frame();
                    return _backend->CountStarted(name) > 0;
                }));
            }

            /// Every download arrives, frame after frame, until nothing is pending
            void DeliverAndSettle() {
                Frame();
                EXPECT_TRUE(WaitUntil([&] {
                    _backend->DeliverAll();
                    Frame();
                    return World().IsSettled();
                }));
            }

            void Frames(int count) {
                for (int i = 0; i < count; ++i) {
                    Frame();
                }
            }

            FakeRemoteBackend* _backend = nullptr;

        private:
            UniquePtr<RemoteContent> _previous;
            Vector<Path> _assetLayers;
            EvictProbeSprite _skin{"WorldSkin"};
        };

    }  // namespace

    TEST_F(WorldStreamingDownloadTest, APieceIsNeitherReadNorAskedForUntilItsFilesAreThere) {
        LoadWorld();
        Add(0.0, "streamed/probe");
        const uint64_t loads = CountLoads();
        LogRecorder log;

        Frames(3);
        EXPECT_EQ(_backend->CountStarted(kProbe), 1u);
        EXPECT_EQ(_backend->CountStarted(kPart), 1u);
        EXPECT_EQ(_backend->CountStarted(kClip), 0u);
        _backend->Deliver(kProbe);
        Frames(3);
        EXPECT_EQ(Pieces(), "");
        EXPECT_EQ(World().GetPendingCount(), 1);
        EXPECT_FALSE(World().IsSettled());

        _backend->Deliver(kPart);
        WaitForStart(kClip);
        Frames(3);
        EXPECT_EQ(Pieces(), "");
        EXPECT_EQ(CountLoads(), loads) << "the group asks for nothing that is not there";

        _backend->Deliver(kClip);
        Settle();
        Frame();
        LogEvent::Flush();

        EXPECT_EQ(Pieces(), "Probe 0");
        EXPECT_TRUE(Cached(kClip));
        EXPECT_EQ(_loadsInScene, 0u);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
    }

    TEST_F(WorldStreamingDownloadTest, AFailedDownloadIsAHoleUntilThePieceIsWantedAnew) {
        LoadWorld();
        Add(0.0, "streamed/probe");
        LogRecorder log;
        Frame();
        _backend->Fail(kPart);
        Frames(3);
        LogEvent::Flush();

        EXPECT_EQ(Pieces(), "");
        EXPECT_TRUE(World().IsSettled());
        EXPECT_EQ(log.Count(LogLevel::Error, {"piece 0", "streamed/probe", kPart}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 1u);

        // Past the load distance and not past the margin: it is still wanted
        MoveFocus(14.0f);
        Frames(2);
        MoveFocus(0.0f);
        Frames(2);
        EXPECT_EQ(_backend->CountStarted(kProbe), 1u);

        MoveFocus(static_cast<float>(kApart));
        Frames(2);
        MoveFocus(0.0f);
        DeliverAndSettle();

        EXPECT_EQ(_backend->CountStarted(kPart), 2u);
        EXPECT_EQ(Pieces(), "Probe 0");
    }

    TEST_F(WorldStreamingDownloadTest, AnAssetThatDoesNotComeIsAHoleToo) {
        LoadWorld();
        Add(0.0, "streamed/probe");
        LogRecorder log;
        Frame();
        _backend->DeliverAll();
        WaitForStart(kClip);
        _backend->Fail(kClip);
        Frames(3);
        LogEvent::Flush();

        EXPECT_EQ(Pieces(), "");
        EXPECT_TRUE(World().IsSettled());
        EXPECT_EQ(log.Count(LogLevel::Error, {"streamed/probe", kClip}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 1u);
    }

    TEST_F(WorldStreamingDownloadTest, ATerrainIsShownWithItsGroundOnceItsHeightMapArrived) {
        LoadWorld();
        Add(0.0, "streamed/land");
        LogRecorder log;
        Frame();
        _backend->Deliver(kLand);
        WaitForStart(kHeightMap);
        Frames(3);
        EXPECT_EQ(Pieces(), "");

        _backend->Deliver(kHeightMap);
        Settle();
        LogEvent::Flush();

        ASSERT_EQ(Pieces(), "Land 0");
        EXPECT_NEAR(Require(FindTerrainHeight(Require(Root().TryGetScene()), 0.0f, 0.0f)), 4.0f, 0.01f);
        EXPECT_EQ(_loadsInScene, 0u);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
    }

    TEST_F(WorldStreamingDownloadTest, AHeightMapThatDoesNotComeMakesAHoleThatNamesIt) {
        LoadWorld();
        Add(0.0, "streamed/land");
        LogRecorder log;
        Frame();
        _backend->DeliverAll();
        WaitForStart(kHeightMap);
        _backend->Fail(kHeightMap);
        Frames(3);
        LogEvent::Flush();

        EXPECT_EQ(Pieces(), "");
        EXPECT_TRUE(World().IsSettled());
        EXPECT_EQ(log.Count(LogLevel::Error, {"streamed/land", kHeightMap}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 1u);
    }

    TEST_F(WorldStreamingDownloadTest, TheFilesLeaveAfterTheNodesAndAreFetchedAgain) {
        LoadWorld(0.0f, {}, R"(nodesPerFrame="1")");
        Add(0.0, "streamed/probe");
        DeliverAndSettle();
        ASSERT_EQ(Pieces(), "Probe 0");

        MoveFocus(static_cast<float>(kApart));
        Frame();
        ASSERT_EQ(Pieces(), "Probe 0") << "one node leaves a frame";
        EXPECT_TRUE(_backend->removed.empty());
        Settle();
        Frame();

        ASSERT_EQ(Pieces(), "");
        for (const StringView path : {kProbe, kPart, kClip}) {
            EXPECT_EQ(_backend->CountRemoved(path), 1u) << path.data();
        }
        EXPECT_FALSE(Cached(kClip));

        MoveFocus(0.0f);
        DeliverAndSettle();
        EXPECT_EQ(Pieces(), "Probe 0");
        EXPECT_EQ(_backend->CountStarted(kClip), 2u);
    }

    TEST_F(WorldStreamingDownloadTest, AFileTwoPiecesShareIsFetchedOnceAndStaysWhileOneHoldsIt) {
        LoadWorld();
        Add(0.0, "streamed/probe");
        Add(8.0, "streamed/probe");
        DeliverAndSettle();
        ASSERT_EQ(World().GetLoadedCount(), 2);
        EXPECT_EQ(_backend->started.size(), 3u);

        MoveFocus(-12.0f);
        Settle();
        Frames(2);
        ASSERT_EQ(World().GetLoadedCount(), 1);
        EXPECT_TRUE(_backend->removed.empty());

        World().ClearPieces();
        Settle();
        Frames(2);
        EXPECT_EQ(_backend->removed.size(), 3u);
    }

    TEST_F(WorldStreamingDownloadTest, WhatAMaterialNamesIsFetchedInARoundOfItsOwn) {
        LoadWorld();
        Add(0.0, "streamed/skinned");
        Frame();
        _backend->Deliver(kSkinned);
        WaitForStart(kMaterial);
        EXPECT_EQ(_backend->CountStarted(kTexture), 0u) << "nobody knows of it before the material is loaded";

        _backend->Deliver(kModel);
        _backend->Deliver(kMaterial);
        WaitForStart(kTexture);
        Frames(3);
        EXPECT_EQ(Pieces(), "");
        EXPECT_FALSE(Cached(kTexture));

        _backend->Deliver(kTexture);
        Settle();
        EXPECT_EQ(Pieces(), "Skinned 0");
        EXPECT_TRUE(Cached(kTexture));
        EXPECT_EQ(_loadsInScene, 0u);
    }

    TEST_F(WorldStreamingDownloadTest, APieceDroppedWhileItsFilesAreOnTheWayAbortsThem) {
        LoadWorld();
        Add(0.0, "streamed/probe");
        Frame();

        MoveFocus(static_cast<float>(kApart));
        Frames(2);

        EXPECT_EQ(_backend->aborted.size(), 2u);
        EXPECT_TRUE(World().IsSettled());
        EXPECT_EQ(Pieces(), "");
    }

    TEST_F(WorldStreamingDownloadTest, APieceDroppedWhileItsAssetsLoadLosesItsFilesOnlyAfterTheLoads) {
        LoadWorld();
        Add(0.0, "streamed/probe");
        Frame();
        _backend->DeliverAll();
        WaitForStart(kClip);
        LogRecorder log;
        ResourceManager& resources = CoreManager::GetResourceManager();
        {
            HeldWorkers held(*TaskManager::GetInstance().GetThreadPool(), true);
            ASSERT_TRUE(held.AllHeld());
            _backend->DeliverAll();
            Frame();
            ASSERT_GT(resources.GetPendingCount(), 0u);

            MoveFocus(static_cast<float>(kApart));
            Frames(3);
            EXPECT_TRUE(_backend->removed.empty()) << "the load of the clip has not read it yet";
        }
        ASSERT_TRUE(WaitUntil([&] {
            Frame();
            return resources.GetPendingCount() == 0;
        }));
        Frame();
        LogEvent::Flush();

        EXPECT_EQ(_backend->CountRemoved(kClip), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
    }

    TEST_F(WorldStreamingDownloadTest, ARemovedComponentAbortsItsDownloads) {
        LoadWorld();
        Add(0.0, "streamed/probe");
        Frame();
        const IntrusivePtr<WorldStreamingComponent> world = Node("World").GetComponent<WorldStreamingComponent>();

        Node("World").RemoveComponent(*world);
        Frame();

        EXPECT_EQ(_backend->aborted.size(), 2u);
    }

    TEST_F(WorldStreamingDownloadTest, OnlySoManyPiecesDownloadAtOnceTheNearestFirst) {
        LoadWorld();
        for (int i = 0; i < kSmallPieces; ++i) {
            Add(static_cast<double>(kSmallPieces - i), Format("streamed/p{}", i));
        }
        Frame();

        const size_t first = _backend->started.size();
        ASSERT_GT(first, 0u);
        ASSERT_LT(first, static_cast<size_t>(kSmallPieces));
        for (size_t i = 0; i < kSmallPieces; ++i) {
            EXPECT_EQ(_backend->CountStarted(Format("p{}.xml", i)), i >= kSmallPieces - first ? 1u : 0u) << "piece " << i;
        }
        _backend->Deliver("p5.xml");
        Frames(2);
        EXPECT_EQ(_backend->started.size(), first + 1);
    }

    TEST_F(WorldStreamingDownloadTest, LoadNowAndTheManualClockDoNotWaitForADownload) {
        CoreManager::GetControlService().SetManualClock(true);
        LoadWorld();
        Add(0.0, "streamed/probe");

        Frame();
        World().LoadNow();
        EXPECT_EQ(Pieces(), "");
        EXPECT_FALSE(World().IsSettled());

        _backend->DeliverAll();
        World().LoadNow();
        EXPECT_EQ(Pieces(), "");
        EXPECT_EQ(_backend->CountStarted(kClip), 1u);

        _backend->DeliverAll();
        Frame();
        EXPECT_EQ(Pieces(), "Probe 0");
        EXPECT_TRUE(World().IsSettled());
    }

    TEST_F(WorldStreamingDownloadTest, APieceWhoseFilesThePageCarriesAsksForNothing) {
        LoadWorld();
        Add(0.0);
        Settle();

        EXPECT_EQ(Pieces(), "Cell 0");
        EXPECT_TRUE(_backend->started.empty());
    }

}  // namespace BECore::Tests
