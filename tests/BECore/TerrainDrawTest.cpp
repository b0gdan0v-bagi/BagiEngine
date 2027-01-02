#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Events/RenderEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 17;
        constexpr size_t kChunksPerSide = 4;
        constexpr size_t kChunks = kChunksPerSide * kChunksPerSide;

        // Two tiles of 4 x 4 chunks side by side along X; the eye stands over their border, halfway along them, and looks along -Z
        constexpr const char* kScenesXml = R"(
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

    }  // namespace

    class TerrainDrawTest : public ::testing::Test {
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
            ASSERT_TRUE(deserializer.LoadFromString(kScenesXml));
            _manager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            for (const StringView name : {"West", "East"}) {
                ASSERT_TRUE(Tile(name).SetHeights(Vector<float>(size_t{kSide} * kSide, 0.0f), kSide).has_value());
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
