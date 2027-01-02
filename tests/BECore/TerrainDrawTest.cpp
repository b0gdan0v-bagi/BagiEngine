#include <BECore/Control/ControlService.h>
#include <BECore/TerrainDrawFixture.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Events/RenderEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace TerrainLand;

    /// On the manual clock, where a draw makes every mesh it lacks
    class TerrainDrawTest : public TerrainDrawFixture {
    protected:
        void SetUp() override {
            CoreManager::GetControlService().SetManualClock(true);
            TerrainDrawFixture::SetUp();
        }

        void TearDown() override {
            TerrainDrawFixture::TearDown();
            CoreManager::GetControlService().SetManualClock(false);
        }
    };

    TEST_F(TerrainDrawTest, AChunkIsAnInstanceAtItsTileAndOneBehindTheCameraIsNotDrawn) {
        const Vector<MeshInstance>& instances = Fill();
        ASSERT_EQ(instances.size(), 2 * kChunks);
        EXPECT_EQ(instances.front().model.TransformPoint({}), Vec3(-32.0f, 0.0f, 0.0f));
        EXPECT_EQ(instances.back().model.TransformPoint({}), Vec3(32.0f, 0.0f, 0.0f));
        const Color tint = instances[West(0, 0)].material.tint;
        EXPECT_EQ(tint.r, 0);
        EXPECT_EQ(tint.g, 255);
        const IGpuBuffer& ahead = instances[West(3, 1)].mesh->GetVertexBuffer();
        const IGpuBuffer& behind = instances[West(3, 3)].mesh->GetVertexBuffer();

        _device->NewFrame();
        GetScene().Draw();

        ASSERT_TRUE(_device->errors.empty()) << _device->errors.front().c_str();
        const auto isDrawn = [this](const IGpuBuffer& vertices) {
            return std::any_of(_device->draws.begin(), _device->draws.end(), [&vertices](const RecordedDraw& draw) { return draw.vertexBuffer == &vertices; });
        };
        EXPECT_TRUE(isDrawn(ahead));
        EXPECT_FALSE(isDrawn(behind));
        EXPECT_LE(_device->draws.size(), kChunks) << "the two rows behind the camera are of both tiles";
    }

    TEST_F(TerrainDrawTest, AFarChunkIsCoarserAndAMeshIsMadeOnce) {
        const Vector<MeshInstance>& instances = Fill();
        EXPECT_LT(instances[West(0, 0)].mesh->IndexCount(), instances[West(3, 1)].mesh->IndexCount());
        const Vector<const Mesh*> near = Meshes();
        const uint32_t buffers = _device->buffersCreated;
        TransformComponent& eye = Require(Node("Eye").GetComponent<TransformComponent>());

        eye.SetPosition({0.0f, 500.0f, 0.0f});
        EXPECT_EQ(Fill().size(), 2 * kChunks);
        EXPECT_GT(_device->buffersCreated, buffers) << "a level not asked for before";
        const uint32_t both = _device->buffersCreated;

        eye.SetPosition({0.0f, 5.0f, 0.0f});
        Fill();
        EXPECT_EQ(Meshes(), near);
        EXPECT_EQ(_device->buffersCreated, both);
        EXPECT_EQ(_renderer->waitIdleCalls, 0u);
    }

    TEST_F(TerrainDrawTest, ASteadyFrameAllocatesNothing) {
        _device->NewFrame();
        GetScene().Draw();
        const uint32_t buffers = _device->buffersCreated;

        SceneSpatialSystem& system = System();
        ExpectNoAllocations([&] { EXPECT_TRUE(system.Fill(*_renderer)); });

        EXPECT_EQ(_device->buffersCreated, buffers);
    }

    TEST_F(TerrainDrawTest, ATileThatLeavesOrChangesLetsItsMeshesGoWithoutAWaitAndTheOtherKeepsItsOwn) {
        const Vector<MeshInstance>& instances = Fill();
        const IntrusivePtr<IGpuBuffer> west(&instances.front().mesh->GetVertexBuffer());
        const IntrusivePtr<IGpuBuffer> eastVertices(&instances.back().mesh->GetVertexBuffer());
        const IntrusivePtr<IGpuBuffer> eastIndices(&instances.back().mesh->GetIndexBuffer());
        const Vector<const Mesh*> before = Meshes();
        const uint32_t buffers = _device->buffersCreated;

        Node("East").RemoveComponent("TerrainComponent"_intern);
        EXPECT_TRUE(System().GetFilledScene().instances.empty()) << "they borrow what has left";
        EXPECT_EQ(eastVertices->GetRefCount(), 1) << "only the test holds it";
        EXPECT_EQ(eastIndices->GetRefCount(), 1);
        Fill();

        EXPECT_EQ(Meshes(), Vector<const Mesh*>(before.begin(), before.begin() + kChunks));
        EXPECT_EQ(_device->buffersCreated, buffers);
        EXPECT_GT(west->GetRefCount(), 1);

        ASSERT_TRUE(Tile("West").SetHeights(Vector<float>(size_t{kSide} * kSide, 1.0f), kSide).has_value());
        EXPECT_EQ(Fill().size(), kChunks);
        EXPECT_GT(_device->buffersCreated, buffers);
        EXPECT_EQ(west->GetRefCount(), 1);
        EXPECT_EQ(_renderer->waitIdleCalls, 0u);
    }

    TEST_F(TerrainDrawTest, AHiddenTileKeepsItsMeshesAndAResetDeviceTakesThem) {
        const IntrusivePtr<IGpuBuffer> vertices(&Fill().front().mesh->GetVertexBuffer());
        const uint32_t buffers = _device->buffersCreated;

        Node("East").SetVisible(false);
        EXPECT_EQ(Fill().size(), kChunks);
        Node("East").SetVisible(true);
        EXPECT_EQ(Fill().size(), 2 * kChunks);
        EXPECT_EQ(_device->buffersCreated, buffers);

        RenderEvents::DeviceResetEvent::Emit(false);
        EXPECT_EQ(vertices->GetRefCount(), 1) << "only the test holds it";
        EXPECT_EQ(Fill().size(), 2 * kChunks);
        EXPECT_GT(_device->buffersCreated, buffers);
    }

    TEST_F(TerrainDrawTest, ARendererWithNoDeviceSaysThatTheTerrainIsNotDrawn) {
        _renderer->SetGpuDevice({});

        const Optional<String> note = MakeUndrawn3DNote(*_renderer, GetScene());

        ASSERT_TRUE(note.has_value());
        EXPECT_NE(note->find("terrain"), String::npos);
    }

}  // namespace BECore::Tests
