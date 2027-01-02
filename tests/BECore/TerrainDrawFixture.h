#pragma once

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <Common/EngineEnvironment.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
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

}  // namespace BECore::Tests
