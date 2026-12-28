#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/ModelPose.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/EvictProbe.h>
#include <Common/GlbBuilder.h>
#include <Common/LogRecorder.h>
#include <Common/MathTestSupport.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <CoreSDL/ImageFile.h>
#include <Events/ApplicationEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kMount = "test_scene_models";
        constexpr const char* kSample = "test_scene_models/sample_rig.glb";

        // Two characters of one file, one of them moved; "Empty" names no model
        constexpr const char* kScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Space"><nodes>
    <node name="Eye"><components>
      <component type="TransformComponent" y="1" z="6"/><component type="Camera3DComponent"/>
    </components></node>
    <node name="Sun"><components>
      <component type="TransformComponent"/><component type="DirectionalLightComponent" castShadow="true"/>
    </components></node>
    <node name="First"><components>
      <component type="TransformComponent" x="-2"/><component type="ModelRendererComponent" model="test_scene_models/sample_rig.glb"/>
    </components></node>
    <node name="Second"><components>
      <component type="TransformComponent" x="2" y="1"/><component type="ModelRendererComponent" model="test_scene_models/sample_rig.glb"/>
    </components></node>
    <node name="Empty"><components><component type="ModelRendererComponent"/></components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        Vec3 PlaceOf(const Mat4& matrix) {
            return matrix.TransformPoint({});
        }

    }  // namespace

    /// The folder of the sample model is mounted; every case starts with two nodes that show it on a renderer with a device
    class ModelRendererTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetResourceManager().ClearCache();
            ASSERT_TRUE(CoreManager::GetFileSystem().Mount(PoolString::Intern(kMount), AbsoluteNormalPath(Path(__FILE__).Parent() / "ModelData")));
            UseNewRenderer();
            Load(kScenesXml);
        }

        void TearDown() override {
            _manager.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetFileSystem().Unmount(PoolString::Intern(kMount));
        }

        void UseNewRenderer() {
            _renderer = New<RecordingRenderer>();
            _device = New<RecordingGpuDevice>();
            _renderer->SetGpuDevice(_device);
            _renderer->SetImageDecoder(&DecodePngOrJpegImage);
            CoreManager::GetRendererManager().SetRenderer(_renderer);
        }

        void Load(const char* xml) {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(xml));
            _manager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
        }

        Scene& GetScene() const {
            return *_manager->GetSceneByName("Space"_intern);
        }

        SceneNode& Node(StringView name) const {
            return Require(FindNodeBelow(GetScene().GetRootNode(), name));
        }

        IntrusivePtr<ModelRendererComponent> ModelOf(StringView name) const {
            return Node(name).GetComponent<ModelRendererComponent>();
        }

        SceneSpatialSystem& System() const {
            return *GetScene().FindSystem<SceneSpatialSystem>();
        }

        /// The instances of the next frame
        const Vector<MeshInstance>& Fill() {
            System().Fill(*_renderer);
            return System().GetFilledScene().instances;
        }

        /// The texture of an instance of the next frame (the bar of the sample has one); empty when nothing textured is drawn
        IntrusivePtr<ITexture> TextureDrawn() {
            for (const MeshInstance& instance : Fill()) {
                if (instance.material.texture) {
                    return instance.material.texture;
                }
            }
            return {};
        }

        /// Gives the renderer of @p node the material file at @p path, as an inspector's write does
        void SetMaterial(StringView node, StringView path) const {
            ModelOf(node)->_materialPath = PoolString::Intern(path);
            ModelOf(node)->OnPropertyWritten("materialPath");
        }

        /// Shows in "First", alone and on the camera's ray, a model whose level 0 is a square about its origin and whose level 1, a triangle
        /// far beside it, is what the camera of the scene sees
        void ShowLevels(const TestTempFolder& folder) {
            GlbBuilder builder;
            const uint32_t square = builder.Accessor<float>("VEC3", {-0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f, 0.5f, 0.5f, 0.0f, -0.5f, 0.5f, 0.0f});
            const uint32_t indices = builder.Accessor<uint16_t>("SCALAR", {0, 1, 2, 0, 2, 3});
            const uint32_t aside = builder.Accessor<float>("VEC3", {5.0f, 0.0f, 0.0f, 6.0f, 0.0f, 0.0f, 5.0f, 1.0f, 0.0f});
            const Vector<uint8_t> file = builder.Build(Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}},"indices":{}}}]}},{{"primitives":[{{"attributes":{{"POSITION":{}}}}}]}}],)"
                                                              R"("nodes":[{{"mesh":0,"extensions":{{"MSFT_lod":{{"ids":[1]}}}},"extras":{{"MSFT_screencoverage":[0.9,0]}}}},{{"mesh":1}}])",
                                                              square, indices, aside));
            const String path = folder.Write("levels.glb", String(reinterpret_cast<const char*>(file.data()), file.size()));
            Node("Second").SetVisible(false);
            Require(Node("First").FindTransform()).SetPosition({0.0f, 1.0f, 0.0f});
            ModelOf("First")->_model = PoolString::Intern(StringView(path));
            ModelOf("First")->ReloadModel();
            ASSERT_TRUE(ModelOf("First")->GetModel());
        }

        /// A bar of a skin and a rigid plate each
        static constexpr size_t kInstancesPerModel = 2;

        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<RecordingGpuDevice> _device;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(ModelRendererTest, TheSampleIsDrawnAtRestByTheNodesWorldMatrix) {
        const auto component = ModelOf("Second");
        ASSERT_TRUE(component && component->GetModel());
        const ModelData& data = component->GetModel()->GetData();
        ModelPose rest;
        ResetToRest(data, rest);
        Vector<Mat4> world;
        ComputeWorldMatrices(data, rest, world);

        const Vector<MeshInstance>& instances = Fill();

        ASSERT_EQ(instances.size(), 2 * kInstancesPerModel) << "the node without a model draws nothing";
        size_t skinned = 0;
        for (size_t i = kInstancesPerModel; i < instances.size(); ++i) {
            const MeshInstance& instance = instances[i];
            if (instance.mesh->JointCount() > 0) {
                ++skinned;
                // The node of the model places a skin, the joints do the rest
                EXPECT_EQ(PlaceOf(instance.model), Vec3(2.0f, 1.0f, 0.0f));
                ASSERT_EQ(instance.joints.size(), data.skins.front().joints.size());
                EXPECT_EQ(instance.joints.data(), component->GetSkinPalettes()[0].data());
            }
        }
        EXPECT_EQ(skinned, 1u);
        for (size_t node = 0; node < data.nodes.size(); ++node) {
            ExpectVecNear(PlaceOf(component->GetNodeMatrices()[node]), PlaceOf(world[node]));
        }
    }

    TEST_F(ModelRendererTest, NodesOfOneFileShareItsMeshesAndAreOneDrawPerPrimitive) {
        GetScene().Draw();

        ASSERT_TRUE(_device->errors.empty()) << _device->errors.front().c_str();
        const Vector<MeshInstance>& instances = System().GetFilledScene().instances;
        ASSERT_EQ(instances.size(), 2 * kInstancesPerModel);
        for (size_t i = 0; i < kInstancesPerModel; ++i) {
            EXPECT_EQ(instances[i].mesh, instances[i + kInstancesPerModel].mesh);
            EXPECT_EQ(instances[i].material.texture, instances[i + kInstancesPerModel].material.texture);
        }
        size_t litDraws = 0;
        for (const RecordedDraw& draw : _device->draws) {
            if (draw.depthTextures[1] != nullptr) {
                ++litDraws;
                EXPECT_EQ(draw.instanceCount, 2u);
            }
        }
        EXPECT_EQ(litDraws, kInstancesPerModel);
    }

    TEST_F(ModelRendererTest, AWrittenModelIsSwappedAndAWriteThatChangesNothingKeepsThePose) {
        const auto component = ModelOf("First");
        ModelPose moved = component->GetPose();
        for (ModelTransform& local : moved.locals) {
            local.translation.x += 1.0f;
        }
        component->SetPose(moved);

        component->OnPropertyWritten({});
        EXPECT_EQ(component->GetPose().locals.front().translation, moved.locals.front().translation);

        component->_model = {};
        component->OnPropertyWritten("model");
        EXPECT_FALSE(component->GetModel());
        EXPECT_TRUE(component->GetNodeMatrices().empty());
        EXPECT_EQ(Fill().size(), kInstancesPerModel);

        component->_model = PoolString::Intern(kSample);
        component->ReloadModel();
        ASSERT_TRUE(component->GetModel());
        EXPECT_NE(component->GetPose().locals.front().translation, moved.locals.front().translation) << "at rest again";
        EXPECT_EQ(Fill().size(), 2 * kInstancesPerModel);
    }

    TEST_F(ModelRendererTest, APoseOfAnotherModelIsIgnored) {
        const auto component = ModelOf("First");
        const size_t nodes = component->GetPose().locals.size();

        component->SetPose(ModelPose{});

        EXPECT_EQ(component->GetPose().locals.size(), nodes);
    }

    TEST_F(ModelRendererTest, WhatNoNodeShowsIsLetGoAfterTheGpuIsIdle) {
        const IntrusivePtr<ITexture> texture = TextureDrawn();
        ASSERT_TRUE(texture);

        // Hidden: the model keeps what it has on the renderer
        Node("First").SetVisible(false);
        Node("Second").SetVisible(false);
        const uint32_t waits = _renderer->waitIdleCalls;
        EXPECT_TRUE(Fill().empty());
        EXPECT_EQ(_renderer->waitIdleCalls, waits);
        EXPECT_GT(texture->GetRefCount(), 1u);

        Node("First").RemoveComponent("ModelRendererComponent"_intern);
        EXPECT_TRUE(System().GetFilledScene().instances.empty()) << "its joints are gone";
        Node("Second").RemoveComponent("ModelRendererComponent"_intern);
        Fill();

        EXPECT_EQ(_renderer->waitIdleCalls, waits + 1);
        EXPECT_EQ(texture->GetRefCount(), 1u);
    }

    TEST_F(ModelRendererTest, AnotherRendererGetsItsOwnAndTheCleanUpLetsEverythingGo) {
        const IntrusivePtr<ITexture> first = TextureDrawn();
        const IntrusivePtr<RecordingRenderer> before = _renderer;

        UseNewRenderer();
        const IntrusivePtr<ITexture> second = TextureDrawn();
        ASSERT_TRUE(first && second);

        EXPECT_NE(first, second);
        EXPECT_EQ(first->GetRefCount(), 1u);

        ApplicationEvents::ApplicationCleanUpEvent::Emit();
        EXPECT_EQ(second->GetRefCount(), 1u);
    }

    TEST_F(ModelRendererTest, ARendererWithoutADeviceIsOneError) {
        _renderer->SetGpuDevice({});
        const LogRecorder log;

        GetScene().Draw();
        GetScene().Draw();
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"cannot draw in 3D"}), 1u);
    }

    TEST_F(ModelRendererTest, AModelThatDoesNotLoadIsOneErrorAndShowsNothing) {
        const LogRecorder log;

        for (const char* name : {"First", "Second"}) {
            ModelOf(name)->_model = "test_scene_models/missing.glb"_intern;
            ModelOf(name)->OnPropertyWritten("model");
            ModelOf(name)->OnPropertyWritten("model");
        }
        EXPECT_TRUE(Fill().empty());
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"missing.glb"}), 1u);
    }

    TEST_F(ModelRendererTest, AMaterialFileDrawsEveryPrimitiveAndKeepsTheTexturesItDoesNotName) {
        const TestTempFolder folder("model_material");
        const ScopedContentMount mount(folder.Root());
        const String tinted = folder.Write("tinted.material.xml", R"(<Material><parameters><item name="tint" x="0.5019608" y="1" z="1"/></parameters></Material>)");
        // The whole of its texture, as the model's maps are
        const EvictProbeSprite sprite("ModelOverride", {0.0f, 0.0f, 16.0f, 16.0f});
        const String pictured = folder.Write("pictured.material.xml", R"(<Material><textures><item name="baseColor" spriteId="ModelOverride"/></textures></Material>)");
        const Vector<MeshInstance> own = Fill();
        ASSERT_EQ(own.size(), 2 * kInstancesPerModel);
        const uint32_t loads = ModelOf("First")->GetLoadCount();

        SetMaterial("First", tinted);
        const Vector<MeshInstance> withTint = Fill();
        SetMaterial("First", pictured);
        const Vector<MeshInstance> withPicture = Fill();
        SetMaterial("First", {});
        const Vector<MeshInstance>& again = Fill();

        ASSERT_EQ(withTint.size(), own.size());
        ASSERT_EQ(withPicture.size(), own.size());
        ASSERT_EQ(again.size(), own.size());
        for (size_t i = 0; i < kInstancesPerModel; ++i) {
            EXPECT_EQ(withTint[i].material.tint.r, 128) << i;
            EXPECT_EQ(withTint[i].material.tint.g, 255) << i;
            EXPECT_EQ(withTint[i].material.texture, own[i].material.texture) << i;
            EXPECT_EQ(withTint[i].material.normalMap, own[i].material.normalMap) << i;
            EXPECT_TRUE(withPicture[i].material.texture) << i;
            EXPECT_NE(withPicture[i].material.texture, own[i].material.texture) << i;
            EXPECT_EQ(withPicture[i].material.normalMap, own[i].material.normalMap) << i;
            EXPECT_EQ(again[i].material.texture, own[i].material.texture) << i;
            EXPECT_EQ(again[i].material.tint.r, own[i].material.tint.r) << i;
        }
        for (size_t i = kInstancesPerModel; i < own.size(); ++i) {
            EXPECT_EQ(withTint[i].material.tint.r, own[i].material.tint.r) << "the other renderer of the model";
        }
        EXPECT_EQ(ModelOf("First")->GetLoadCount(), loads) << "a material leaves the pose";
    }

    TEST_F(ModelRendererTest, AModelsNormalMapAndASpritePartOfAMaterialNeverShareASurface) {
        const TestTempFolder folder("model_material_part");
        const ScopedContentMount mount(folder.Root());
        const EvictProbeSprite part("ModelPart");
        const String coloured = folder.Write("coloured.material.xml", R"(<Material><textures><item name="baseColor" spriteId="ModelPart"/></textures></Material>)");
        const String bumped = folder.Write("bumped.material.xml", R"(<Material><textures><item name="normalMap" spriteId="ModelPart"/></textures></Material>)");
        const Vector<MeshInstance> own = Fill();
        SetMaterial("First", coloured);
        const Vector<MeshInstance> withColour = Fill();
        SetMaterial("First", bumped);
        const Vector<MeshInstance>& withBumps = Fill();

        ASSERT_EQ(withColour.size(), own.size());
        ASSERT_EQ(withBumps.size(), own.size());
        size_t mapped = 0;
        for (size_t i = 0; i < kInstancesPerModel; ++i) {
            EXPECT_FALSE(withColour[i].material.normalMap) << i;
            if (!own[i].material.texture || !own[i].material.normalMap) {
                continue;
            }
            ++mapped;
            EXPECT_EQ(withBumps[i].material.texture, own[i].material.texture) << i;
            EXPECT_EQ(withBumps[i].material.normalMap, own[i].material.normalMap) << i;
            EXPECT_TRUE(withBumps[i].material.uvRect == own[i].material.uvRect) << i;
        }
        EXPECT_GT(mapped, 0u) << "the sample has a primitive with a colour and a normal map";
    }

    TEST_F(ModelRendererTest, ASteadyFrameWithAMaterialFileAllocatesNothing) {
        const TestTempFolder folder("model_material_steady");
        const ScopedContentMount mount(folder.Root());
        SetMaterial("First", folder.Write("steady.material.xml", R"(<Material><parameters><item name="tint" x="0.5"/></parameters></Material>)"));
        Fill();

        ExpectNoAllocations([&] { System().Fill(*_renderer); });
    }

    TEST_F(ModelRendererTest, ASteadyFrameAllocatesNothing) {
        const auto component = ModelOf("First");
        const ModelPose pose = component->GetPose();
        Fill();

        ExpectNoAllocations([&] {
            component->SetPose(pose);
            System().Fill(*_renderer);
        });
    }

    TEST_F(ModelRendererTest, APickGoesByLevel0WhateverLevelIsDrawn) {
        const TestTempFolder folder("model_levels");
        const ScopedContentMount mount(folder.Root());
        ASSERT_NO_FATAL_FAILURE(ShowLevels(folder));
        GetScene().Draw();
        const Vector<MeshInstance>& instances = System().GetFilledScene().instances;
        ASSERT_EQ(instances.size(), 1u);
        EXPECT_GT(Require(WorldBounds(instances[0])).min.x, 4.0f) << "level 1 is drawn";

        const Optional<SpatialHit> hit = System().PickAt(GetScene().GetDrawOutputSize() * 0.5f);

        EXPECT_EQ(Require(hit).component, ModelOf("First").Get());
    }

    TEST_F(ModelRendererTest, ASteadyFrameOfAModelWithLevelsAllocatesNothing) {
        const TestTempFolder folder("model_levels");
        const ScopedContentMount mount(folder.Root());
        ASSERT_NO_FATAL_FAILURE(ShowLevels(folder));
        Fill();

        ExpectNoAllocations([&] { System().Fill(*_renderer); });
    }

    TEST_F(ModelRendererTest, ACopyOfANodeReadFromItsXmlShowsTheSameModel) {
        const IntrusivePtr<SceneNode> copy = GetScene().DuplicateNode(Node("Second"));

        ASSERT_TRUE(copy);
        const auto component = copy->GetComponent<ModelRendererComponent>();
        ASSERT_TRUE(component);
        EXPECT_EQ(component->_model, PoolString::Intern(kSample));
        EXPECT_TRUE(component->GetModel());
        EXPECT_EQ(Fill().size(), 3 * kInstancesPerModel);
    }

}  // namespace BECore::Tests
