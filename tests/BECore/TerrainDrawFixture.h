#pragma once

#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <Common/EngineEnvironment.h>
#include <Common/HeldWorkers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/Wait.h>
#include <TaskSystem/TaskManager.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace TerrainLand {

        inline constexpr uint32_t kSide = 17;
        inline constexpr size_t kChunksPerSide = 4;
        inline constexpr size_t kChunks = kChunksPerSide * kChunksPerSide;

        // Two tiles of 4 x 4 chunks side by side along X; the eye stands over their border, halfway along them, and looks along -Z
        inline constexpr const char* kScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Land"><nodes>
    <node name="Eye"><components>
      <component type="TransformComponent" y="5"/>
      <component type="Camera3DComponent" fovYDegrees="90" nearPlane="0.5" farPlane="500"/>
    </components></node>
    <node name="West"><components>
      <component type="TransformComponent" x="-32"/>
      <component type="TerrainComponent" chunkCells="4" lodDistance="20"><size x="64" y="64"/><material><tint r="0" g="255" b="0" a="255"/></material></component>
    </components></node>
    <node name="East"><components>
      <component type="TransformComponent" x="32"/>
      <component type="TerrainComponent" chunkCells="4" lodDistance="20"><size x="64" y="64"/></component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        /// Where a chunk of the west tile is among the instances: row by row from -Z, each from -X
        constexpr size_t West(size_t column, size_t row) {
            return row * kChunksPerSide + column;
        }

    }  // namespace TerrainLand

    /// The scene of TerrainLand over flat generated ground, on a recording renderer
    class TerrainDrawFixture : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _renderer = New<RecordingRenderer>();
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            _device = New<RecordingGpuDevice>();
            _renderer->SetGpuDevice(_device);
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(TerrainLand::kScenesXml));
            _manager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            for (const StringView name : {"West", "East"}) {
                ASSERT_TRUE(Tile(name).SetHeights(Vector<float>(size_t{TerrainLand::kSide} * TerrainLand::kSide, 0.0f), TerrainLand::kSide).has_value());
            }
        }

        void TearDown() override {
            _manager.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
        }

        Scene& GetScene() const {
            return *_manager->GetSceneByName("Land"_intern);
        }

        SceneNode& Node(StringView name) const {
            return Require(FindNodeBelow(GetScene().GetRootNode(), name));
        }

        TerrainComponent& Tile(StringView name) const {
            return Require(Node(name).GetComponent<TerrainComponent>());
        }

        /// The tiles of the scene made it at their attach
        SceneSpatialSystem& System() const {
            return *GetScene().FindSystem<SceneSpatialSystem>();
        }

        const Vector<MeshInstance>& Fill() {
            EXPECT_TRUE(System().Fill(*_renderer));
            return System().GetFilledScene().instances;
        }

        /// The meshes of the last Fill(), by identity
        Vector<const Mesh*> Meshes() const {
            Vector<const Mesh*> meshes;
            for (const MeshInstance& instance : System().GetFilledScene().instances) {
                meshes.push_back(instance.mesh);
            }
            return meshes;
        }

        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<RecordingGpuDevice> _device;
        IntrusivePtr<SceneManager> _manager;
    };

    /// What the frame of the tasks runs of a background task in a build without threads; elsewhere the pool does
    inline void RunSlices(TaskScheduler::Duration budget = TaskManager::GetInstance().GetFrameBudget()) {
        if (TaskScheduler* const scheduler = TaskManager::GetInstance().GetScheduler()) {
            scheduler->ProcessBackgroundSlices(budget);
        }
    }

    /// On the real clock, where a draw may wait for meshes
    class TerrainPlayFixture : public TerrainDrawFixture {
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
            using TerrainLand::kSide;
            ASSERT_TRUE(Tile(tile).SetHeights(Vector<float>(size_t{kSide} * kSide, height), kSide).has_value());
        }

        /// The height of the flat ground a mesh was made of: its box reaches down by the skirts only
        static float GroundOf(const MeshInstance& instance) {
            return Require(instance.mesh->GetBounds()).max.y;
        }

        void MoveEye(const Vec3& position) {
            Require(Node("Eye").GetComponent<TransformComponent>()).SetPosition(position);
        }

        Optional<HeldWorkers> _held;
    };

}  // namespace BECore::Tests
