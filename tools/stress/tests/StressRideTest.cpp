#include <BECore/Config/XmlDocument.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Streaming/StreamingPlan.h>
#include <BECore/Scene/Streaming/WorldStreamingComponent.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <Common/LogRecorder.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/ScopedContentMount.h>
#include <Stress/Components/StressRideComponent.h>
#include <Stress/Components/StressRunComponent.h>
#include <Stress/RideField.h>
#include <gtest/gtest.h>
#include <numbers>
#include <tests/StressSceneFixture.h>

namespace BECore::Stress::Tests {

    /// The shipped scene with the shipped tile, on the manual clock: what is wanted is shown in the update that wants it, and nothing is read in the background
    class StressRideTest : public StressSceneFixture {
    protected:
        void SetUp() override {
            const Path app = Path(BagiContentRoots::kEngine) / "tools" / "stress";
            _config.emplace(MountPoints::config, app / "config");
            _assets.emplace(app / "assets");
            ASSERT_TRUE(_config->IsMounted() && _assets->IsMounted());
            CoreManager::GetControlService().SetManualClock(true);
        }

        void TearDown() override {
            StressSceneFixture::TearDown();
            CoreManager::GetControlService().SetManualClock(false);
            CoreManager::GetResourceManager().ClearCache();
            _assets.reset();
            _config.reset();
        }

        void StartRide(uint32_t count, const Vector<String>& more = {}) {
            Vector<String> arguments = {"--stress-scene=ride", Format("--stress-count={}", count)};
            arguments.insert(arguments.end(), more.begin(), more.end());
            StartGame(arguments);
        }

        /// Updates until the world has taken in the count and holds its pieces
        void LoadRide() {
            constexpr int kMostUpdates = 8;
            Update();
            for (int i = 0; i < kMostUpdates && !World().IsSettled(); ++i) {
                Update();
            }
            ASSERT_TRUE(World().IsSettled());
        }

        SceneNode& RideField() const {
            return Field("StressRide");
        }
        WorldStreamingComponent& World() const {
            return *RideField().GetComponent<WorldStreamingComponent>();
        }
        StressRideComponent& Ride() const {
            return *RideField().GetComponent<StressRideComponent>();
        }
        Vec3 CameraPosition() const {
            return Node("StressRide", "Camera"_intern).FindTransform()->GetPosition();
        }

        Optional<BECore::Tests::ScopedContentLayer> _config;
        Optional<BECore::Tests::ScopedAssetsLayer> _assets;
    };

    TEST_F(StressRideTest, TheCountMakesThatManyPiecesAndASmallerOneDropsThem) {
        const BECore::Tests::LogRecorder log;
        StartRide(4);
        LoadRide();
        EXPECT_EQ(World().GetPieces().size(), 4u);
        EXPECT_EQ(World().GetLoadedCount(), 4);

        SetCount(1);
        LoadRide();
        EXPECT_EQ(World().GetPieces().size(), 1u);
        EXPECT_EQ(World().GetLoadedCount(), 1);
        EXPECT_EQ(RideField().GetChildren().size(), 1u);

        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {}), 0u);
    }

    TEST_F(StressRideTest, ACountAboveTheMostTilesMakesTheMost) {
        StartRide(kMaxRideTiles + 1);
        Update();

        EXPECT_EQ(World().GetPieces().size(), kMaxRideTiles);
    }

    // The road's bed is cut into the samples of the file, so the ground is compared as it is drawn and collided
    TEST_F(StressRideTest, TheOppositeBordersOfTheTileAreEqual) {
        StartRide(1);
        LoadRide();
        ASSERT_EQ(RideField().GetChildren().size(), 1u);
        const auto terrain = RideField().GetChildren()[0]->GetComponent<TerrainComponent>();
        ASSERT_TRUE(terrain);
        EXPECT_EQ(terrain->_size, (Vec2{static_cast<float>(kRideTileSize), static_cast<float>(kRideTileSize)}));
        EXPECT_EQ(terrain->_maxHeight, kRideMaxHeight);
        const HeightField& ground = terrain->GetHeightField();
        ASSERT_GT(ground.Side(), 1u);
        const uint32_t last = ground.Side() - 1;
        for (uint32_t i = 0; i <= last; ++i) {
            EXPECT_EQ(ground.Sample(0, i), ground.Sample(last, i)) << "row " << i;
            EXPECT_EQ(ground.Sample(i, 0), ground.Sample(i, last)) << "column " << i;
        }
    }

    TEST_F(StressRideTest, TheCameraStandsWhereItsFrameSaysOverTheGround) {
        constexpr uint32_t kCount = 4;
        StartRide(kCount);
        for (int frame = 0; frame < 40; ++frame) {
            Update();
        }

        EXPECT_GT(Ride().GetRideFrame(), 0u);
        const Vec3 expected = RideAt(kCount, Ride().GetRideFrame()).place.ToFloat();
        const Vec3 position = CameraPosition();
        EXPECT_EQ(position.x, expected.x);
        EXPECT_EQ(position.z, expected.z);
        const Optional<float> ground = FindTerrainHeight(GetScene("StressRide"), position.x, position.z);
        ASSERT_TRUE(ground.has_value());
        EXPECT_GT(position.y, *ground);

        SetCount(1);
        Update();
        EXPECT_EQ(Ride().GetRideFrame(), 0u) << "a change of the state starts the ride again";
    }

    TEST_F(StressRideTest, TheWorldIsLoadedBeforeTheCameraGoesAndBeforeTheFirstSample) {
        StartRide(4, {"--stress-frames=3", "--stress-warmup=0"});
        _renderer->SetGpuDevice(New<BECore::Tests::RecordingGpuDevice>());
        StressRunComponent& run = *Node("StressRide", "Run"_intern).GetComponent<StressRunComponent>();
        run.SetLineSink([](const String&) {});
        FrameStatsCollector& stats = CoreManager::GetFrameStats();

        for (int frame = 0; frame < 20 && !run.IsDone(); ++frame) {
            const bool wasSettled = World().IsSettled();
            stats.BeginFrame(false);
            Update();
            stats.EndFrame({}, {});
            if (!wasSettled) {
                ASSERT_EQ(Ride().GetRideFrame(), 0u) << frame;
                ASSERT_EQ(run.GetRecordedCount(), 0u) << frame;
            }
        }

        EXPECT_TRUE(run.IsDone());
        EXPECT_GE(Ride().GetRideFrame(), 3u) << "the measured frames are of a ride";
    }

    // What the benchmark is for: a run of its length brings and drops tiles all the way, so the distances of the scene file have to fit the path
    TEST_F(StressRideTest, TilesComeAndGoDuringARunOfTheBenchmark) {
        constexpr uint32_t kCount = 1024;
        constexpr uint64_t kFrames = 1500;
        constexpr size_t kAtLeast = 80;
        XmlDocument document;
        ASSERT_TRUE(document.LoadFromFile(ShippedSceneConfig()));
        const pugi::xml_node world = document.GetRoot().GetPugiNode().find_node([](pugi::xml_node node) { return StringView(node.attribute("type").value()) == "WorldStreamingComponent"; });
        const StreamingDistances distances{.loadDistance = world.attribute("loadDistance").as_float(), .unloadMargin = world.attribute("unloadMargin").as_float()};
        ASSERT_GT(distances.loadDistance, 0.0f);
        Vector<WorldPiece> pieces(kCount);
        for (uint32_t i = 0; i < kCount; ++i) {
            pieces[i].place = PlaceRideTile(i);
            pieces[i].radius = static_cast<float>(0.5 * std::numbers::sqrt2 * kRideTileSize);
        }
        StreamingPlan plan;
        StreamingSelection selection;
        Vector<uint8_t> held(kCount, 0);
        size_t came = 0;
        size_t left = 0;
        for (uint64_t frame = 0; frame <= kFrames; ++frame) {
            plan.Select(pieces, RideAt(kCount, frame).place, distances, [&held](size_t piece) { return held[piece] != 0; }, selection);
            for (const StreamingWanted& wanted : selection.wanted) {
                came += !wanted.held && frame > 0 ? 1 : 0;
                held[wanted.piece] = 1;
            }
            for (const size_t piece : selection.dropped) {
                ++left;
                held[piece] = 0;
            }
        }

        EXPECT_GE(came, kAtLeast);
        EXPECT_GE(left, kAtLeast);
    }

}  // namespace BECore::Stress::Tests
