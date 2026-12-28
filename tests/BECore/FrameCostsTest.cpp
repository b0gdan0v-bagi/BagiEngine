#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/Render3D/FrameCosts.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/GlbBuilder.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <CoreSDL/ImageFile.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint64_t kCubeTriangles = 12;
        constexpr uint64_t kSquareTriangles = 2;
        constexpr uint32_t kShadowResolution = 256;
        constexpr uint32_t kCascades = 3;
        // Against the camera of a Camera3D, which looks from (0, 0, 5) at the origin
        constexpr Vec3 kLeft{-1.0f, 0.0f, 0.0f};
        constexpr Vec3 kRight{1.0f, 0.0f, 0.0f};
        constexpr Vec3 kFarAside{100.0f, 0.0f, 0.0f};
        /// Outside the view, inside a shadow box of a radius of kWideRadius
        constexpr Vec3 kAboveTheView{0.0f, 12.0f, 0.0f};
        constexpr float kWideRadius = 30.0f;

        /// What the device was asked for in the passes with a colour attachment (main) or without one (shadow)
        FrameCostDraws AskedOfDevice(const RecordingGpuDevice& device, bool colored) {
            FrameCostDraws asked;
            for (const RecordedDraw& draw : device.draws) {
                if (draw.pipeline->GetDesc().colorAttachment == colored) {
                    asked.triangles += uint64_t{draw.indexCount / 3} * draw.instanceCount;
                    ++asked.drawCalls;
                }
            }
            return asked;
        }

        void ExpectDraws(const FrameCostDraws& draws, uint32_t drawCalls, uint64_t triangles) {
            EXPECT_EQ(draws.drawCalls, drawCalls);
            EXPECT_EQ(draws.triangles, triangles);
        }

        struct CostFixture {
            CostFixture() : device(New<RecordingGpuDevice>()) {
                renderer.width = 640.0f;
                renderer.height = 480.0f;
                renderer.SetGpuDevice(device);
                cube = Mesh::Create(*device, MakeUnitCube(), "cube"_intern);
                scene.light.direction = Vec3{0.0f, -1.0f, -1.0f};
            }

            /// A cube at @p place that is one thing of the source @p source
            void Add(const Vec3& place, uint32_t source) {
                costs->NameInstances(scene.instances.size(), 1, source);
                scene.instances.push_back(MeshInstance{cube.Get(), Material{}, Mat4::Translation(place)});
            }

            uint32_t Source(const void* owner, const char* name) {
                return costs->FindOrAddSource(owner, FrameCostSource{.kind = FrameCostKind::Mesh, .name = String(name)});
            }

            /// A set of one group of @p count cubes at @p place
            void AddSet(const Vec3& place, uint32_t count, float density, uint32_t source) {
                const Vec3 half{0.5f, 0.5f, 0.5f};
                Vector<InstanceData> data(count, InstanceBatches::MakeData(MeshInstance{cube.Get(), Material{}, Mat4::Translation(place)}));
                const uint32_t bytes = static_cast<uint32_t>(data.size() * sizeof(InstanceData));
                buffers.push_back(device->CreateBuffer({BufferUsage::Vertex, bytes, {}}, {reinterpret_cast<const std::byte*>(data.data()), bytes}));
                groups.push_back(MakeUnique<InstanceGroup>(InstanceGroup{Aabb{place - half, place + half}, 0, count}));
                costs->NameSet(scene.instanceSets.size(), source);
                scene.instanceSets.push_back(InstanceSet{cube.Get(), Material{}, buffers.back().Get(), {groups.back().get(), 1}, density, 100.0f});
            }

            void Render() {
                device->commands.clear();
                device->draws.clear();
                device->NewFrame();
                const std::expected<void, String> rendered = renderer3D.Render(renderer, scene, PassDesc{});
                EXPECT_TRUE(rendered.has_value()) << (rendered ? "" : rendered.error().c_str());
                EXPECT_TRUE(device->errors.empty()) << device->errors.front().c_str();
            }

            /// One frame with the report asked for, whose totals are what the device was asked for
            const FrameCosts& Measure() {
                renderer3D.RequestFrameCosts(costs);
                Render();
                EXPECT_TRUE(costs->IsDone());
                for (const FrameCostPass pass : {FrameCostPass::Main, FrameCostPass::Shadow}) {
                    SCOPED_TRACE(pass == FrameCostPass::Main ? "main" : "shadow");
                    const FrameCostDraws asked = AskedOfDevice(*device, pass == FrameCostPass::Main);
                    ExpectDraws(costs->Total(pass), asked.drawCalls, asked.triangles);
                }
                return *costs;
            }

            /// The row of the source named @p name; an empty one when the report has none
            FrameCostRow Row(const char* name) const {
                for (const FrameCostRow& row : costs->Rows()) {
                    if (row.source.name == name) {
                        return row;
                    }
                }
                return {};
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<Mesh> cube;
            IntrusivePtr<FrameCosts> costs = New<FrameCosts>();
            Vector<IntrusivePtr<IGpuBuffer>> buffers;
            Vector<UniquePtr<InstanceGroup>> groups;
            Scene3D scene;
            Renderer3D renderer3D;
            int first = 0;  ///< an address for a source
            int second = 0;
        };

    }  // namespace

    TEST(FrameCostsTest, ACulledInstanceIsInNoRowAndNoTotal) {
        CostFixture f;
        f.Add({}, f.Source(&f.first, "seen"));
        f.Add(kFarAside, f.Source(&f.second, "aside"));
        const FrameCosts& costs = f.Measure();

        ASSERT_EQ(costs.Rows().size(), 1u);
        EXPECT_EQ(f.Row("seen").instances, 1u);
        ExpectDraws(f.Row("seen").main, 1, kCubeTriangles);
        ExpectDraws(f.Row("seen").shadow, 0, 0);
        ExpectDraws(costs.Total(FrameCostPass::Main), 1, kCubeTriangles);
    }

    TEST(FrameCostsTest, TheShadowMapIsCountedApartFromTheLitPassAndTheOccludersNotAtAll) {
        CostFixture f;
        f.scene.light.shadow = DirectionalShadow{.radius = kWideRadius, .resolution = kShadowResolution};
        f.Add({}, f.Source(&f.first, "seen"));
        f.Add(kAboveTheView, f.Source(&f.second, "above"));
        f.Measure();

        EXPECT_EQ(f.Row("above").instances, 0u);
        ExpectDraws(f.Row("above").main, 0, 0);
        ExpectDraws(f.Row("above").shadow, 1, kCubeTriangles);
        ExpectDraws(f.Row("seen").main, 1, kCubeTriangles);
        ExpectDraws(f.Row("seen").shadow, 1, kCubeTriangles);

        f.scene.ambientOcclusion.strength = 1.0f;
        f.costs->Restart();
        f.scene.instances.clear();
        f.Add({}, f.Source(&f.first, "seen"));
        f.renderer3D.RequestFrameCosts(f.costs);
        f.Render();

        // The occluders are one more depth pass of the same casters
        EXPECT_GT(AskedOfDevice(*f.device, false).drawCalls, 1u);
        ExpectDraws(f.costs->Total(FrameCostPass::Shadow), 1, kCubeTriangles);
    }

    TEST(FrameCostsTest, ADrawSharedBySeveralSourcesIsADrawCallOfEachAndOneOfThePass) {
        CostFixture f;
        const uint32_t pair = f.Source(&f.first, "pair");
        f.Add(kLeft, pair);
        f.Add({}, f.Source(&f.second, "single"));
        f.Add(kRight, pair);
        const FrameCosts& costs = f.Measure();

        ExpectDraws(f.Row("pair").main, 1, 2 * kCubeTriangles);
        EXPECT_EQ(f.Row("pair").instances, 2u);
        ExpectDraws(f.Row("single").main, 1, kCubeTriangles);
        ExpectDraws(costs.Total(FrameCostPass::Main), 1, 3 * kCubeTriangles);
    }

    TEST(FrameCostsTest, EveryCascadeThatDrawsAgainCountsAgain) {
        CostFixture f;
        f.scene.light.shadow = DirectionalShadow{.resolution = kShadowResolution, .cascades = kCascades, .distance = 30.0f};
        f.Add({}, f.Source(&f.first, "cube"));
        f.Measure();

        EXPECT_EQ(f.Row("cube").instances, 1u);
        ExpectDraws(f.Row("cube").shadow, kCascades, kCascades * kCubeTriangles);
    }

    TEST(FrameCostsTest, ASetsCopiesCountOnceWhateverDrawsThemAndByTheDensity) {
        CostFixture f;
        const uint32_t field = f.Source(&f.first, "field");
        // Two primitives of one field: the same copies twice
        f.AddSet(kLeft, 8, 0.5f, field);
        f.AddSet(kLeft, 8, 0.5f, field);
        f.AddSet(kFarAside, 8, 1.0f, f.Source(&f.second, "aside"));
        f.Measure();

        ASSERT_EQ(f.costs->Rows().size(), 1u);
        EXPECT_EQ(f.Row("field").instances, 4u);
        ExpectDraws(f.Row("field").main, 2, 2 * 4 * kCubeTriangles);
    }

    TEST(FrameCostsTest, BillboardsAreOneRow) {
        CostFixture f;
        const Array<Billboard, 3> puffs{Billboard{.position = kLeft}, Billboard{}, Billboard{.position = kRight}};
        f.scene.billboardGroups.push_back(BillboardGroup{.billboards = {puffs.data(), 2}});
        f.scene.billboardGroups.push_back(BillboardGroup{.billboards = {puffs.data() + 2, 1}, .blend = BlendMode::Add});
        const FrameCosts& costs = f.Measure();

        ASSERT_EQ(costs.Rows().size(), 1u);
        const FrameCostRow& row = costs.Rows()[0];
        EXPECT_EQ(row.source.kind, FrameCostKind::Particles);
        EXPECT_EQ(row.instances, 3u);
        ExpectDraws(row.main, costs.Total(FrameCostPass::Main).drawCalls, 3 * kSquareTriangles);
    }

    TEST(FrameCostsTest, ARequestIsForOneRender) {
        CostFixture f;
        const uint32_t source = f.Source(&f.first, "cube");  // a finished report looks no owner up
        f.Add({}, source);
        f.Measure();
        f.Add(kLeft, source);
        f.Render();

        EXPECT_EQ(f.costs->GetRefCount(), 1u);
        ExpectDraws(f.costs->Total(FrameCostPass::Main), 1, kCubeTriangles);
    }

    TEST(FrameCostsTest, TheSeeThroughPassBehindScreenReflectionsIsCountedAndTheReflectionsAreNot) {
        CostFixture f;
        f.scene.post.tonemap = Tonemap::Aces;
        f.scene.screenReflections.strength = 1.0f;
        f.Add({}, f.Source(&f.first, "cube"));
        f.scene.instances.back().material.roughness = 0.1f;
        f.Add(kLeft, f.Source(&f.first, "cube"));
        f.scene.instances.back().material.tint = Color{255, 255, 255, 128};
        f.AddSet(kRight, 1, 1.0f, f.Source(&f.second, "set"));
        f.scene.instanceSets.back().material.tint = Color{255, 255, 255, 128};

        f.renderer3D.RequestFrameCosts(f.costs);
        f.Render();

        ASSERT_TRUE(std::ranges::any_of(f.device->draws, [](const RecordedDraw& draw) { return draw.pipeline->GetDesc().blend == BlendMode::Add; })) << "no reflections drawn";
        ExpectDraws(f.Row("cube").main, 2, 2 * kCubeTriangles);
        ExpectDraws(f.Row("set").main, 1, kCubeTriangles);
        ExpectDraws(f.costs->Total(FrameCostPass::Main), 3, 3 * kCubeTriangles);
    }

    namespace {

        // The camera, the sun, two renderers of one model, a box and a field of two copies of the model, over a tile of ground
        constexpr const char* kScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Space"><nodes>
    <node name="Eye"><components>
      <component type="TransformComponent" y="1" z="8"/><component type="Camera3DComponent"/>
    </components></node>
    <node name="Sun"><components>
      <component type="TransformComponent"/><component type="DirectionalLightComponent" castShadow="true"/>
    </components></node>
    <node name="Crate"><components>
      <component type="TransformComponent"/><component type="MeshRendererComponent"/>
    </components></node>
    <node name="Signs"><components><component type="TransformComponent"/></components><children>
      <node name="A"><components>
        <component type="TransformComponent" x="-2"/><component type="ModelRendererComponent" model="{0}"/>
      </components></node>
      <node name="B"><components>
        <component type="TransformComponent" x="2"/><component type="ModelRendererComponent" model="{0}"/>
      </components></node>
    </children></node>
    <node name="Field"><components>
      <component type="TransformComponent" y="1"/>
      <component type="ModelScatterComponent" shadowDistance="50" flatSize="0">
        <models><item model="{0}"/></models>
        <places><item><position x="1"/></item><item><position x="-1"/></item></places>
      </component>
    </components></node>
    <node name="Ground"><components>
      <component type="TransformComponent" y="-2"/>
      <component type="TerrainComponent" chunkCells="4"><size x="4" y="4"/></component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr uint32_t kHeightSide = 5;

    }  // namespace

    class FrameCostsSceneTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetResourceManager().ClearCache();
            GlbBuilder builder;
            const uint32_t square = builder.Accessor<float>("VEC3", {-0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f, 0.5f, 0.5f, 0.0f, -0.5f, 0.5f, 0.0f});
            const uint32_t indices = builder.Accessor<uint16_t>("SCALAR", {0, 1, 2, 0, 2, 3});
            const Vector<uint8_t> file = builder.Build(Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}},"indices":{}}}]}}],"nodes":[{{"mesh":0}}])", square, indices));
            _model = _folder.Write("sign.glb", String(reinterpret_cast<const char*>(file.data()), file.size()));

            _renderer = New<RecordingRenderer>();
            _device = New<RecordingGpuDevice>();
            _renderer->SetGpuDevice(_device);
            _renderer->SetImageDecoder(&DecodePngOrJpegImage);
            CoreManager::GetRendererManager().SetRenderer(_renderer);

            XmlDeserializer deserializer;
            const String xml = Format(kScenesXml, _model);
            ASSERT_TRUE(deserializer.LoadFromString(xml.c_str()));
            _manager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            TerrainComponent& ground = Require(Require(FindNodeBelow(GetScene().GetRootNode(), "Ground")).GetComponent<TerrainComponent>());
            ASSERT_TRUE(ground.SetHeights(Vector<float>(size_t{kHeightSide} * kHeightSide, 0.0f), kHeightSide).has_value());
        }

        void TearDown() override {
            _manager.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetResourceManager().ClearCache();
        }

        Scene& GetScene() const {
            return *_manager->GetSceneByName("Space"_intern);
        }

        SceneSpatialSystem& System() const {
            return *GetScene().FindSystem<SceneSpatialSystem>();
        }

        TestTempFolder _folder{"frame_costs"};
        ScopedContentMount _content{_folder.Root()};
        String _model;
        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<RecordingGpuDevice> _device;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(FrameCostsSceneTest, EachSourceOfASceneIsOneRowNamedByItsNodeOrFile) {
        const IntrusivePtr<FrameCosts> costs = New<FrameCosts>();
        System().RequestFrameCosts(costs);
        System().Draw();
        ASSERT_TRUE(costs->IsDone());

        const auto row = [&costs](FrameCostKind kind) {
            const Span<const FrameCostRow> rows = costs->Rows();
            EXPECT_EQ(std::count_if(rows.begin(), rows.end(), [kind](const FrameCostRow& each) { return each.source.kind == kind; }), 1);
            const auto found = std::find_if(rows.begin(), rows.end(), [kind](const FrameCostRow& each) { return each.source.kind == kind; });
            return found != rows.end() ? *found : FrameCostRow{};
        };
        EXPECT_EQ(costs->Rows().size(), 4u);

        const FrameCostRow crate = row(FrameCostKind::Mesh);
        EXPECT_EQ(crate.source.name, "Crate");
        EXPECT_EQ(crate.source.node, "Crate");
        EXPECT_EQ(crate.instances, 1u);
        EXPECT_EQ(crate.main.triangles, kCubeTriangles);

        const FrameCostRow signs = row(FrameCostKind::Model);
        EXPECT_EQ(signs.source.node, "Signs/A");
        EXPECT_EQ(signs.source.model.ToStringView(), StringView(_model));
        EXPECT_EQ(signs.source.levels, 1u);
        EXPECT_EQ(signs.instances, 2u);
        EXPECT_EQ(signs.main.triangles, 2 * kSquareTriangles);

        const FrameCostRow field = row(FrameCostKind::Scatter);
        EXPECT_EQ(field.source.node, "Field");
        EXPECT_EQ(field.source.model.ToStringView(), StringView(_model));
        EXPECT_EQ(field.instances, 2u);
        EXPECT_EQ(field.main.triangles, 2 * kSquareTriangles);

        const FrameCostRow ground = row(FrameCostKind::Terrain);
        EXPECT_EQ(ground.source.node, "Ground");
        EXPECT_GT(ground.instances, 0u);
        EXPECT_GT(ground.main.triangles, 0u);

        // Nothing is under no name here but the sky, which this scene has none of
        uint64_t named = 0;
        for (const FrameCostRow& each : costs->Rows()) {
            named += each.main.triangles;
        }
        EXPECT_EQ(named, costs->Total(FrameCostPass::Main).triangles);
    }

    TEST_F(FrameCostsSceneTest, AFillWithoutARequestAllocatesNothingAndADroppedOneIsLetGoOf) {
        System().Draw();
        System().Draw();
        System().RequestFrameCosts(New<FrameCosts>());

        // The only holder of the request is the system, which the first fill finds
        EXPECT_TRUE(System().Fill(*_renderer));
        ExpectNoAllocations([&] { EXPECT_TRUE(System().Fill(*_renderer)); });
    }

}  // namespace BECore::Tests
