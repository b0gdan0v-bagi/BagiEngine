#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/DecalComponent.h>
#include <BECore/Scene/Spatial/MeshRendererComponent.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <BECore/Scene/Spatial/ModelScatterComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/GlbBuilder.h>
#include <Common/Printers.h>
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

        constexpr float kTolerance = 1e-5f;
        constexpr uint32_t kTerrainSide = 9;

        // Where each drawn thing stands along X, which is how its instances are told apart
        constexpr float kBoxAt = -20.0f;
        constexpr float kModelAt = -10.0f;
        constexpr float kGroundAt = 30.0f;

        // {0} is the model. "Mark" is under a moved and scaled parent, "Plain" keeps every default
        constexpr const char* kSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Marks"><nodes>
    <node name="Eye"><components>
      <component type="TransformComponent" y="2" z="8"/><component type="Camera3DComponent"/>
    </components></node>
    <node name="Box"><components>
      <component type="TransformComponent" x="-20"/>
      <component type="MeshRendererComponent"><faceMaterial/></component>
    </components></node>
    <node name="Model"><components>
      <component type="TransformComponent" x="-10"/><component type="ModelRendererComponent" model="{0}"/>
    </components></node>
    <node name="Field"><components>
      <component type="TransformComponent"/>
      <component type="ModelScatterComponent" flatSize="0">
        <models><item model="{0}"/></models>
        <places><item/></places>
      </component>
    </components></node>
    <node name="Ground"><components>
      <component type="TransformComponent" x="30"/><component type="TerrainComponent" chunkCells="4" lodDistance="0"><size x="8" y="8"/></component>
    </components></node>
    <node name="Rig"><components><component type="TransformComponent" x="1" scaleX="2" scaleY="2" scaleZ="2"/></components><children>
      <node name="Mark"><components>
        <component type="TransformComponent" x="0.5"/>
        <component type="DecalComponent" order="3" angleFadeStart="30" angleFadeEnd="45" drawDistance="50" fadeRange="5">
          <size x="1" y="0.25" z="3"/><material><tint r="255" g="0" b="0" a="128"/></material>
        </component>
      </components></node>
    </children></node>
    <node name="Plain"><components><component type="DecalComponent"/></components></node>
  </nodes></scene>
</scenes></SceneManager>)";

    }  // namespace

    class SceneSpatialDecalTest : public ::testing::Test {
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
            const String model = _folder.Write("square.glb", String(reinterpret_cast<const char*>(file.data()), file.size()));
            _renderer = New<RecordingRenderer>();
            _renderer->SetGpuDevice(New<RecordingGpuDevice>());
            _renderer->SetImageDecoder(&DecodePngOrJpegImage);
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            Load(Format(kSceneXml, model));
        }

        void TearDown() override {
            _manager.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetResourceManager().ClearCache();
        }

        void Load(const String& xml) {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(xml.c_str()));
            _manager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            const auto ground = Node("Ground").GetComponent<TerrainComponent>();
            ASSERT_TRUE(Require(ground).SetHeights(Vector<float>(size_t{kTerrainSide} * kTerrainSide, 0.0f), kTerrainSide).has_value());
        }

        Scene& GetScene() const {
            return *_manager->GetSceneByName("Marks"_intern);
        }

        SceneNode& Node(StringView name) const {
            return Require(FindNodeBelow(GetScene().GetRootNode(), name));
        }

        DecalComponent& Decal3(StringView name) const {
            return Require(Node(name).GetComponent<DecalComponent>());
        }

        SceneSpatialSystem& System() const {
            return *GetScene().FindSystem<SceneSpatialSystem>();
        }

        /// The next picture
        const Scene3D& Fill() {
            EXPECT_TRUE(System().Fill(*_renderer));
            return System().GetFilledScene();
        }

        /// Whether the instances that stand at @p x take decals; they have to agree, and there have to be @p count of them
        bool TakesDecals(float x, size_t count) {
            size_t found = 0;
            size_t taking = 0;
            for (const MeshInstance& instance : Fill().instances) {
                if (instance.model(0, 3) == x) {
                    ++found;
                    taking += instance.receiveDecals ? 1 : 0;
                }
            }
            EXPECT_EQ(found, count) << "at " << x;
            EXPECT_TRUE(taking == 0 || taking == found) << "at " << x;
            return taking != 0;
        }

        bool CopiesTakeDecals() {
            const Scene3D& scene = Fill();
            return At(scene.instanceSets, 0).receiveDecals;
        }

        /// The fields ReportProblems() names for the decal of @p node, in order, each followed by a space
        String ProblemFields(StringView node) const {
            ComponentProblems problems(&CoreManager::GetFileSystem());
            Decal3(node).ReportProblems(Node(node), problems);
            String fields;
            for (const ComponentProblem& problem : problems.GetAll()) {
                fields += problem.field;
                fields += ' ';
            }
            return fields;
        }

        TestTempFolder _folder{"spatialdecal"};
        ScopedContentMount _content{_folder.Root()};
        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(SceneSpatialDecalTest, ADecalIsItsNodesBoxTimesItsSizeWithItsFields) {
        const Vector<Decal>& decals = Fill().decals;
        ASSERT_EQ(decals.size(), 2u);

        const Decal& mark = decals[0];
        EXPECT_EQ(mark.model(0, 3), 2.0f) << "the parent's place and scale";
        EXPECT_NEAR(mark.model(0, 0), 2.0f, kTolerance);
        EXPECT_NEAR(mark.model(1, 1), 0.5f, kTolerance);
        EXPECT_NEAR(mark.model(2, 2), 6.0f, kTolerance);
        EXPECT_EQ(mark.order, 3);
        EXPECT_NEAR(mark.angleFadeStart, 30.0f * kDegreesToRadians, kTolerance);
        EXPECT_NEAR(mark.angleFadeEnd, 45.0f * kDegreesToRadians, kTolerance);
        EXPECT_EQ(mark.drawDistance, 50.0f);
        EXPECT_EQ(mark.fadeRange, 5.0f);
        EXPECT_TRUE(ColorsEqual(mark.material.tint, Color{255, 0, 0, 128}));

        const Decal& plain = decals[1];
        EXPECT_EQ(plain.model(0, 0), 1.0f);
        EXPECT_EQ(plain.model(1, 1), 0.5f);
        EXPECT_EQ(plain.model(2, 2), 1.0f);
        EXPECT_EQ(plain.order, 0);
        EXPECT_EQ(plain.blend, BlendMode::Alpha);
        EXPECT_NEAR(plain.angleFadeStart, kDefaultDecalAngleFadeStart, kTolerance);
        EXPECT_NEAR(plain.angleFadeEnd, kDefaultDecalAngleFadeEnd, kTolerance);
        EXPECT_EQ(plain.drawDistance, 0.0f);
    }

    TEST_F(SceneSpatialDecalTest, HiddenDisabledRemovedAndEmptyDecalsLeaveThePicture) {
        ASSERT_EQ(Fill().decals.size(), 2u);

        Node("Rig").SetVisible(false);
        EXPECT_EQ(Fill().decals.size(), 1u) << "the nodes below go with it";
        Node("Rig").SetVisible(true);
        Decal3("Plain").SetEnabled(false);
        EXPECT_EQ(Fill().decals.size(), 1u);
        Decal3("Plain").SetEnabled(true);
        Decal3("Plain")._size.y = 0.0f;
        EXPECT_EQ(Fill().decals.size(), 1u);
        EXPECT_EQ(ProblemFields("Plain"), "size ");
        Decal3("Plain")._size.y = 1.0f;
        EXPECT_EQ(Fill().decals.size(), 2u);
        EXPECT_EQ(ProblemFields("Plain"), "");

        Node("Plain").RemoveComponent("DecalComponent"_intern);
        EXPECT_TRUE(System().GetFilledScene().decals.empty()) << "what was filled borrows the material of the one that left";
        EXPECT_EQ(Fill().decals.size(), 1u);
    }

    TEST_F(SceneSpatialDecalTest, TheBlendFollowsTheMaterialFileAndAShaderOfItsOwnIsNamed) {
        DecalComponent& decal = Decal3("Plain");
        decal._material.materialPath = PoolString::Intern(_folder.Write("dirt.material.xml", R"(<Material blend="Multiply"/>)"));
        decal.OnPropertyWritten("material");
        EXPECT_EQ(Back(Fill().decals).blend, BlendMode::Multiply);
        EXPECT_EQ(ProblemFields("Plain"), "");

        decal._material.materialPath = PoolString::Intern(_folder.Write("own.material.xml", R"(<Material shader="Terrain"/>)"));
        decal.OnPropertyWritten("material");
        EXPECT_EQ(ProblemFields("Plain"), "material ");
    }

    TEST_F(SceneSpatialDecalTest, ReceiveDecalsOfARendererReachesWhatItDraws) {
        constexpr size_t kBodyAndFace = 2;
        constexpr size_t kChunks = 4;
        MeshRendererComponent& box = Require(Node("Box").GetComponent<MeshRendererComponent>());
        ModelRendererComponent& model = Require(Node("Model").GetComponent<ModelRendererComponent>());
        TerrainComponent& ground = Require(Node("Ground").GetComponent<TerrainComponent>());
        ModelScatterComponent& field = Require(Node("Field").GetComponent<ModelScatterComponent>());

        EXPECT_TRUE(TakesDecals(kBoxAt, kBodyAndFace));
        EXPECT_TRUE(TakesDecals(kModelAt, 1));
        EXPECT_TRUE(TakesDecals(kGroundAt, kChunks));
        EXPECT_FALSE(CopiesTakeDecals()) << "scattered copies are left alone unless they ask";

        box._receiveDecals = false;
        model._receiveDecals = false;
        ground._receiveDecals = false;
        field._receiveDecals = true;
        EXPECT_FALSE(TakesDecals(kBoxAt, kBodyAndFace));
        EXPECT_FALSE(TakesDecals(kModelAt, 1));
        EXPECT_FALSE(TakesDecals(kGroundAt, kChunks));
        EXPECT_TRUE(CopiesTakeDecals());
    }

    TEST_F(SceneSpatialDecalTest, ASavedSceneKeepsItsDecalsAndWhoTakesThem) {
        Require(Node("Box").GetComponent<MeshRendererComponent>())._receiveDecals = false;
        Require(Node("Field").GetComponent<ModelScatterComponent>())._receiveDecals = true;
        XmlSerializer serializer;
        _manager->Serialize(serializer);
        const String saved = serializer.SaveToString();
        _manager.Reset();
        ASSERT_NO_FATAL_FAILURE(Load(saved));

        const Vector<Decal>& decals = Fill().decals;
        ASSERT_EQ(decals.size(), 2u);
        EXPECT_EQ(decals[0].order, 3);
        EXPECT_NEAR(decals[0].model(1, 1), 0.5f, kTolerance);
        EXPECT_NEAR(decals[0].angleFadeEnd, 45.0f * kDegreesToRadians, kTolerance);
        EXPECT_EQ(decals[0].fadeRange, 5.0f);
        EXPECT_TRUE(ColorsEqual(decals[0].material.tint, Color{255, 0, 0, 128}));
        EXPECT_FALSE(TakesDecals(kBoxAt, 2));
        EXPECT_TRUE(CopiesTakeDecals());
    }

    TEST_F(SceneSpatialDecalTest, ASteadyFillWithDecalsAllocatesNothing) {
        SceneSpatialSystem& system = System();
        ASSERT_EQ(Fill().decals.size(), 2u);
        Fill();
        ExpectNoAllocations([&] { EXPECT_TRUE(system.Fill(*_renderer)); });
    }

}  // namespace BECore::Tests
