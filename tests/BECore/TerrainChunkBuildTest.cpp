// The chunk meshes of a shown tile made in the background, and what is drawn until they are there

#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Terrain/TerrainChunkBuild.h>
#include <BECore/Terrain/TerrainStrips.h>
#include <BECore/TerrainDrawFixture.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <Common/AllocCheck.h>
#include <Common/HeldWorkers.h>
#include <Common/Wait.h>
#include <Events/RenderEvents.h>
#include <TaskSystem/TaskManager.h>
#include <cstring>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace TerrainLand;

    namespace {

        /// What the frame of the tasks runs of a background task in a build without threads; elsewhere the pool does
        void RunSlices(TaskScheduler::Duration budget = TaskManager::GetInstance().GetFrameBudget()) {
            if (TaskScheduler* const scheduler = TaskManager::GetInstance().GetScheduler()) {
                scheduler->ProcessBackgroundSlices(budget);
            }
        }

        template <typename T>
        bool HasSameBytes(const Vector<T>& left, const Vector<T>& right) {
            return left.size() == right.size() && std::memcmp(left.data(), right.data(), left.size() * sizeof(T)) == 0;
        }

        /// Ground with a slope, a bump and the bed of a road, so that levels, skirts and border walls all differ between its chunks
        HeightField MakeRoughGround(uint32_t side) {
            Vector<float> samples;
            for (uint32_t row = 0; row < side; ++row) {
                for (uint32_t column = 0; column < side; ++column) {
                    samples.push_back(0.3f * static_cast<float>(column) + static_cast<float>((column * 7 + row * 13) % 5));
                }
            }
            TerrainStrip road;
            road.points = {{-32.0f, 4.0f, 3.0f}, {32.0f, 6.0f, -5.0f}};
            return CarveTerrainStrips(Require(HeightField::FromSamples(samples, side, {64.0f, 64.0f})), {&road, 1});
        }

    }  // namespace

    /// On the real clock, where a draw may wait for meshes
    class TerrainChunkBuildTest : public TerrainDrawFixture {
    protected:
        void SetUp() override {
            TerrainDrawFixture::SetUp();
            CoreManager::GetFrameDemand().Reset();
        }

        void TearDown() override {
            _held.reset();
            CoreManager::GetPlaySession().Reset();
            CoreManager::GetControlService().SetManualClock(false);
            TerrainDrawFixture::TearDown();
            CoreManager::GetFrameDemand().Reset();
            CoreManager::GetTime().Reset();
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

        /// The next frame, with no slice of a background task
        const Vector<MeshInstance>& NextFill() {
            CoreManager::GetTime().Advance(1.0 / 60);
            return Fill();
        }

        /// Frames until @p done
        template <typename TDone>
        bool FillUntil(TDone&& done) {
            return WaitUntil([&] {
                RunSlices();
                NextFill();
                return done();
            });
        }

        /// Whether the next fill asks for a frame after it
        bool AsksForFrame() {
            FrameDemand& demand = CoreManager::GetFrameDemand();
            const FrameDemand::Clock::time_point now{};
            demand.Reset();
            demand.Configure({.mode = FramePacingMode::OnDemand});
            for (int i = 0; i <= FrameDemand::kSettleFrames; ++i) {  // what a new loop owes
                demand.BeginFrame(now);
                demand.EndFrame();
            }
            demand.BeginFrame(now);
            NextFill();
            demand.EndFrame();
            return demand.Plan(now, {}).kind == FramePlanKind::Frame;
        }

        bool SettleGround() {
            return WaitUntil([&] {
                RunSlices();
                return !AsksForFrame();
            });
        }

        void RaiseGround(StringView tile, float height) {
            ASSERT_TRUE(Tile(tile).SetHeights(Vector<float>(size_t{kSide} * kSide, height), kSide).has_value());
        }

        /// The height of the ground a mesh of the west tile was made of: its box reaches down by the skirts only
        static float GroundOf(const MeshInstance& instance) {
            return Require(instance.mesh->GetBounds()).max.y;
        }

        void MoveEye(const Vec3& position) {
            Require(Node("Eye").GetComponent<TransformComponent>()).SetPosition(position);
        }

        Optional<HeldWorkers> _held;
    };

    TEST_F(TerrainChunkBuildTest, AMeshOfTheBackgroundIsThatOfACallAndTheNearestComesFirst) {
        constexpr uint32_t kChunkCells = 4;
        const auto heights = New<TerrainHeights>(MakeRoughGround(kSide));
        const TerrainView view{{20.0f, 5.0f, -20.0f}, 10.0f};
        const IntrusivePtr<TerrainChunkBuild> build = TerrainChunkBuild::StartTile(heights, kChunkCells, view);

        const TerrainCut expected = CutTerrain(heights->GetField(), kChunkCells);
        Optional<TerrainCut> cut;
        size_t made = 0;
        float lastDistance = 0.0f;
        ASSERT_TRUE(WaitUntil([&] {
            RunSlices();
            if (!cut) {
                cut = build->TakeCut();
            }
            for (const TerrainChunkLevel* chunk = build->FindMade(); chunk != nullptr; chunk = build->FindMade()) {
                const Aabb& bounds = expected.bounds[chunk->chunk];
                EXPECT_EQ(chunk->level, SelectTerrainLevel(bounds, view.eye, view.lodDistance, expected.grid.maxLevel));
                EXPECT_GE(TerrainChunkDistance(bounds, view.eye), lastDistance);
                lastDistance = TerrainChunkDistance(bounds, view.eye);
                const auto column = static_cast<uint32_t>(chunk->chunk % kChunksPerSide);
                const auto row = static_cast<uint32_t>(chunk->chunk / kChunksPerSide);
                const MeshData inCall = MakeTerrainChunk(heights->GetField(), expected.grid, column, row, chunk->level);
                EXPECT_TRUE(HasSameBytes(build->GetMesh().vertices, inCall.vertices) && HasSameBytes(build->GetMesh().indices, inCall.indices)) << "chunk " << chunk->chunk;
                build->DropMesh();
                ++made;
            }
            return build->IsOver();
        }));

        EXPECT_EQ(made, kChunks);
        ASSERT_TRUE(cut.has_value());
        ASSERT_EQ(cut->bounds.size(), expected.bounds.size());
        EXPECT_TRUE(HasSameBytes(cut->bounds, expected.bounds));
    }

    TEST_F(TerrainChunkBuildTest, TheOldLevelIsDrawnUntilTheNewOneIsThere) {
        NextFill();
        const Vector<const Mesh*> near = Meshes();
        const uint32_t buffers = _device->buffersCreated;
        HoldTasks();

        MoveEye({0.0f, 500.0f, 0.0f});
        EXPECT_TRUE(AsksForFrame());
        EXPECT_TRUE(AsksForFrame()) << "also while the meshes are on the way";
        EXPECT_EQ(Meshes(), near);
        EXPECT_EQ(_device->buffersCreated, buffers);

        LetGo();
        ASSERT_TRUE(SettleGround());
        const Vector<MeshInstance>& far = NextFill();
        ASSERT_EQ(far.size(), 2 * kChunks);
        constexpr uint32_t kQuadWithSkirts = 5 * 6;
        for (const MeshInstance& instance : far) {
            EXPECT_EQ(instance.mesh->IndexCount(), kQuadWithSkirts) << "the last level";
        }
        EXPECT_FALSE(AsksForFrame());
    }

    TEST_F(TerrainChunkBuildTest, ATileWhoseGroundChangedGoesOverAsAWhole) {
        NextFill();
        const Vector<const Mesh*> before = Meshes();
        HoldTasks();

        RaiseGround("West", 1.0f);
        EXPECT_TRUE(AsksForFrame());
        EXPECT_EQ(Meshes(), before);

        LetGo();
        ASSERT_TRUE(FillUntil([&] {
            const Vector<MeshInstance>& instances = System().GetFilledScene().instances;
            EXPECT_EQ(instances.size(), 2 * kChunks);
            const auto raised = std::count_if(instances.begin(), instances.end(), [](const MeshInstance& instance) { return GroundOf(instance) == 1.0f; });
            EXPECT_TRUE(raised == 0 || raised == static_cast<ptrdiff_t>(kChunks)) << raised;
            return raised != 0;
        }));
        EXPECT_EQ(Meshes()[kChunks], before[kChunks]) << "the other tile keeps its own";
    }

    TEST_F(TerrainChunkBuildTest, GroundThatChangesAtEveryFrameStillShows) {
        NextFill();
        float height = 0.0f;
        float shown = 0.0f;
        int changes = 0;

        ASSERT_TRUE(FillUntil([&] {
            height += 1.0f;
            RaiseGround("West", height);
            const float now = GroundOf(System().GetFilledScene().instances.front());
            EXPECT_GE(now, shown);
            changes += now > shown ? 1 : 0;
            shown = now;
            return changes >= 3;
        }));
    }

    TEST_F(TerrainChunkBuildTest, ATileThatLeavesOrLosesItsGroundGivesItsBuildUp) {
        NextFill();
        HoldTasks();
        RaiseGround("West", 1.0f);
        RaiseGround("East", 1.0f);
        NextFill();

        Node("East").RemoveComponent("TerrainComponent"_intern);
        Tile("West")._size = {};
        Tile("West").OnPropertyWritten("size");
        EXPECT_FALSE(System().Fill(*_renderer)) << "no ground is left to draw";
        EXPECT_EQ(_device->GetLive().Of(LiveKind::Buffer).count, 0u);

        LetGo();
        const uint32_t buffers = _device->buffersCreated;
        for (int i = 0; i < 3; ++i) {
            RunSlices();
            CoreManager::GetTime().Advance(1.0 / 60);
            System().Fill(*_renderer);
        }
        EXPECT_EQ(_device->buffersCreated, buffers);
    }

    TEST_F(TerrainChunkBuildTest, AResetDeviceAndAnotherRendererMakeTheGroundAnewInTheCall) {
        NextFill();
        HoldTasks();
        RaiseGround("West", 1.0f);
        NextFill();

        RenderEvents::DeviceResetEvent::Emit(false);
        EXPECT_EQ(GroundOf(NextFill().front()), 1.0f);
        EXPECT_EQ(System().GetFilledScene().instances.size(), 2 * kChunks);

        RaiseGround("West", 2.0f);
        EXPECT_EQ(GroundOf(NextFill().front()), 1.0f);
        const IntrusivePtr<RecordingGpuDevice> first = _device;
        _renderer = New<RecordingRenderer>();
        _device = New<RecordingGpuDevice>();
        _renderer->SetGpuDevice(_device);
        CoreManager::GetRendererManager().SetRenderer(_renderer);
        EXPECT_EQ(GroundOf(NextFill().front()), 2.0f);
        EXPECT_EQ(first->GetLive().Of(LiveKind::Buffer).count, 0u);

        LetGo();
        ASSERT_TRUE(SettleGround());
        EXPECT_EQ(_device->buffersCreated, 2 * 2 * kChunks) << "a vertex and an index buffer a chunk: nothing of the builds before";
    }

    TEST_F(TerrainChunkBuildTest, TheManualClockTheEditorAndAShotDrawWhatIsAskedInTheCall) {
        NextFill();
        HoldTasks();
        float height = 0.0f;
        const auto expectsAtOnce = [&](const char* what) {
            SCOPED_TRACE(what);
            height += 1.0f;
            RaiseGround("West", height);
            EXPECT_FALSE(AsksForFrame());
            EXPECT_EQ(GroundOf(System().GetFilledScene().instances.front()), height);
        };

        CoreManager::GetControlService().SetManualClock(true);
        expectsAtOnce("the manual clock");
        CoreManager::GetControlService().SetManualClock(false);

        CoreManager::GetPlaySession().BeginEditing();
        expectsAtOnce("the editor");
        CoreManager::GetPlaySession().Reset();

        Camera3D eye;
        eye.position = {0.0f, 500.0f, 0.0f};
        GetScene().SetShotOverride({.eye = eye});
        expectsAtOnce("a shot");
        constexpr uint32_t kQuadWithSkirts = 5 * 6;
        EXPECT_EQ(System().GetFilledScene().instances.front().mesh->IndexCount(), kQuadWithSkirts) << "the level its own eye asks";
        GetScene().SetShotOverride({});

        height += 1.0f;
        RaiseGround("West", height);
        EXPECT_TRUE(AsksForFrame()) << "playing on waits again";
    }

    TEST_F(TerrainChunkBuildTest, AFrameUploadsNoMoreThanItsBytes) {
        // Chunks of 64 x 64 cells in full: a tile is several times the bytes of a frame
        constexpr uint32_t kLargeSide = 257;
        Node("East").SetVisible(false);
        TerrainComponent& tile = Tile("West");
        tile._chunkCells = 64;
        tile._lodDistance = 0.0f;
        const auto raise = [&tile](float height) { ASSERT_TRUE(tile.SetHeights(Vector<float>(size_t{kLargeSide} * kLargeSide, height), kLargeSide).has_value()); };
        ASSERT_NO_FATAL_FAILURE(raise(0.0f));
        ASSERT_TRUE(SettleGround());
        const LiveCounts::Totals before = _device->GetLive().Of(LiveKind::Buffer);
        ASSERT_GT(before.bytes, 2 * TerrainSets::kMaxUploadBytesPerFrame);

        ASSERT_NO_FATAL_FAILURE(raise(1.0f));
        uint64_t last = before.bytes;
        int uploads = 0;
        ASSERT_TRUE(FillUntil([&] {
            const uint64_t now = _device->GetLive().Of(LiveKind::Buffer).bytes;
            if (GroundOf(System().GetFilledScene().instances.front()) == 1.0f) {
                return true;  // the old meshes went
            }
            EXPECT_LE(now - last, TerrainSets::kMaxUploadBytesPerFrame);
            uploads += now != last ? 1 : 0;
            last = now;
            return false;
        }));
        EXPECT_GE(uploads, 2);
        EXPECT_EQ(_device->GetLive().Of(LiveKind::Buffer), before);
    }

    TEST_F(TerrainChunkBuildTest, ASteadyFrameAndOneThatWaitsAllocateNothing) {
        ASSERT_TRUE(SettleGround());
        SceneSpatialSystem& system = System();
        ExpectNoAllocations([&] { EXPECT_TRUE(system.Fill(*_renderer)); });

        HoldTasks();
        RaiseGround("West", 1.0f);
        MoveEye({0.0f, 500.0f, 0.0f});
        NextFill();
        ExpectNoAllocations([&] { EXPECT_TRUE(system.Fill(*_renderer)); });
    }

#if BE_SINGLE_THREAD
    TEST_F(TerrainChunkBuildTest, AFrameWithoutThreadsMakesNoMoreChunksThanItsBudget) {
        const auto heights = New<TerrainHeights>(MakeRoughGround(kSide));
        const IntrusivePtr<TerrainChunkBuild> build = TerrainChunkBuild::StartTile(heights, 4, {{}, 10.0f});
        EXPECT_EQ(build->FindMade(), nullptr) << "nothing runs in the call that asks";

        size_t made = 0;
        for (size_t frame = 0; frame < 2 * kChunks && !build->IsOver(); ++frame) {
            RunSlices(TaskScheduler::Duration::zero());
            if (build->FindMade() != nullptr) {
                build->DropMesh();
                ++made;
            }
            EXPECT_EQ(build->FindMade(), nullptr) << "a budget that is spent at once lets one chunk through";
        }
        EXPECT_EQ(made, kChunks);
    }
#endif

}  // namespace BECore::Tests
