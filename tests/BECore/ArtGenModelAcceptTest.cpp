#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/GltfImport.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <Common/EngineEnvironment.h>
#include <Common/GlbBuilder.h>
#include <Common/JsonDoc.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Model3D/ArtGenModelAccept.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// A file of @p triangles triangles with no normals, so the engine holds three vertices for each
        String ModelBytes(size_t triangles) {
            Vector<float> positions;
            for (size_t i = 0; i < triangles; ++i) {
                const float x = static_cast<float>(i);
                for (const float value : {x, 0.0f, 0.0f, x + 1.0f, 0.0f, 0.0f, x, 1.0f, 0.0f}) {
                    positions.push_back(value);
                }
            }
            GlbBuilder glb;
            const uint32_t accessor = glb.Accessor<float>("VEC3", Span<const float>(positions.data(), positions.size()));
            const Vector<uint8_t> bytes = glb.Build(Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}}}}]}}],"nodes":[{{"mesh":0}}])", accessor));
            return String(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        }

        uint32_t TrianglesOf(const ModelRendererComponent& renderer) {
            const ModelResource& model = Require(renderer.GetModel().Get());
            size_t indices = 0;
            for (const ModelMesh& mesh : model.GetData().meshes) {
                for (const ModelPrimitive& primitive : mesh.primitives) {
                    indices += primitive.mesh.indices.size();
                }
            }
            return static_cast<uint32_t>(indices / 3);
        }

        constexpr StringView kNodes = R"(<node name="Hero"><components>
  <component type="ModelRendererComponent"/>
</components></node>
<node name="Plain"/>)";

        constexpr StringView kRookPath = "assets/artgen/rook.glb";

    }  // namespace

    class ArtGenModelAcceptTest : public ::testing::Test {
    protected:
        void SetUp() override {
            folder = TestTempDirectory("artgen_model_accept");
            MakeEmptyDirectory(folder);
            MakeDirectory(folder / "out");
            MakeDirectory(folder / "assets");
            source = folder / "out" / "rook_7.glb";
            provenance = folder / "out" / "rook_7.artgen.json";
            WriteFile(source, ModelBytes(2));
            WriteFile(provenance, R"({"seed": 7, "subject": "rook"})");
        }

        void TearDown() override {
            RemoveDirectory(folder);
        }

        Path folder;
        Path source;
        Path provenance;
    };

    TEST_F(ArtGenModelAcceptTest, TheFileGoesInAsItIsWithTheRecordAndTheCounts) {
        const auto written = WriteModelIntoAssets(source, provenance, folder / "assets", "rook");
        ASSERT_TRUE(written.has_value()) << written.error().c_str();
        EXPECT_EQ(written->modelPath, kRookPath);
        EXPECT_EQ(written->counts.triangles, 2u);
        EXPECT_EQ(ReadFile(folder / "assets" / "artgen" / "rook.glb"), ReadFile(source));

        const JsonDoc record(ReadFile(folder / "assets" / "artgen" / "rook.artgen.json"));
        EXPECT_EQ(Require(Require(record.Root().Find("seed")).AsDouble()), 7) << "the generation's record stays";
        const JsonView accepted = Require(record.Root().Find("accepted"));
        String model;
        ASSERT_TRUE(Require(accepted.Find("model")).ReadText(model));
        EXPECT_EQ(model, kRookPath);
        EXPECT_EQ(Require(Require(accepted.Find("vertices")).AsDouble()), 6);
    }

    TEST_F(ArtGenModelAcceptTest, ARefusedFileNameOrSourceWritesNothing) {
        const Vector<uint8_t> broken = GlbBuilder().Build(R"("extensionsRequired":["KHR_draco_mesh_compression"])");
        const Path refused = folder / "out" / "refused.glb";
        WriteFile(refused, StringView(reinterpret_cast<const char*>(broken.data()), broken.size()));
        const String sentence = ImportGlb({broken.data(), broken.size()}).error();

        const auto written = WriteModelIntoAssets(refused, provenance, folder / "assets", "rook");
        ASSERT_FALSE(written.has_value());
        EXPECT_NE(written.error().find(sentence), String::npos) << written.error().c_str();
        EXPECT_FALSE(WriteModelIntoAssets(source, provenance, folder / "assets", "../rook").has_value());
        EXPECT_FALSE(WriteModelIntoAssets(folder / "out" / "gone.glb", provenance, folder / "assets", "rook").has_value());
        EXPECT_FALSE(PathExists(folder / "assets" / "artgen"));
    }

    /// The editor's accept over a temporary folder as the top `assets` layer, with a scene whose node shows a model
    class ArtGenModelEditorTest : public ArtGenModelAcceptTest {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            ArtGenModelAcceptTest::SetUp();
            FileSystem& files = CoreManager::GetFileSystem();
            _assetLayers = files.GetMountLayers(MountPoints::assets);
            ASSERT_TRUE(files.Mount(MountPoints::assets, folder / "assets"));

            XmlDeserializer deserializer;
            const String xml = SceneConfigText(kNodes);
            ASSERT_TRUE(deserializer.LoadFromString(xml.c_str()));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            EngineEnvironment::UseSceneManager(_manager);
            scene = _manager->GetActiveScene();
            ASSERT_NE(scene, nullptr);
            hero = FindNodeBelow(scene->GetRootNode(), "Hero");
            plain = FindNodeBelow(scene->GetRootNode(), "Plain");
            ASSERT_NE(hero, nullptr);
            ASSERT_NE(plain, nullptr);
            CoreManager::GetSceneEditHistory().Clear();

            variant.seed = 7;
            variant.kind = "model";
            variant.path = String(source.View());
            variant.provenancePath = String(provenance.View());
        }

        void TearDown() override {
            CoreManager::GetSceneEditHistory().Clear();
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            CoreManager::GetResourceManager().Evict(kRookPath);
            FileSystem& files = CoreManager::GetFileSystem();
            files.Unmount(MountPoints::assets);
            for (const Path& layer : _assetLayers) {
                EXPECT_TRUE(files.Mount(MountPoints::assets, layer));
            }
            ArtGenModelAcceptTest::TearDown();
        }

        ArtGenVariant variant;
        Scene* scene = nullptr;
        SceneNode* hero = nullptr;
        SceneNode* plain = nullptr;

    private:
        IntrusivePtr<SceneManager> _manager;
        Vector<Path> _assetLayers;
    };

    TEST_F(ArtGenModelEditorTest, UseOnTheNodeIsOneUndoStepAndANewAcceptShowsTheNewFile) {
        ModelRendererComponent& renderer = Require(hero->GetComponent<ModelRendererComponent>().Get());

        const auto first = AcceptModelForControl(variant, "rook", hero);
        ASSERT_TRUE(first.has_value()) << first.error().message.c_str();
        EXPECT_EQ(Require(first->model), kRookPath);
        EXPECT_EQ(Require(first->file), String((folder / "assets" / "artgen" / "rook.glb").View()));
        EXPECT_EQ(Require(first->triangles), 2u);
        EXPECT_EQ(Require(first->reloadedModels), 0u) << "no node was on the path yet";
        EXPECT_EQ(Require(first->usedOn), "Hero");
        EXPECT_EQ(renderer._model.ToStringView(), kRookPath);
        EXPECT_EQ(TrianglesOf(renderer), 2u);

        WriteFile(source, ModelBytes(5));
        const auto second = AcceptModelForControl(variant, "rook", nullptr);
        ASSERT_TRUE(second.has_value()) << second.error().message.c_str();
        EXPECT_EQ(Require(second->reloadedModels), 1u);
        EXPECT_EQ(TrianglesOf(renderer), 5u);

        EXPECT_EQ(CoreManager::GetSceneEditHistory().Undo(*scene), EditResult::Applied);
        EXPECT_TRUE(renderer._model.Empty());
        EXPECT_FALSE(renderer.GetModel());
        EXPECT_EQ(CoreManager::GetSceneEditHistory().Undo(*scene), EditResult::NothingToDo) << "the second accept made no step";
    }

    TEST_F(ArtGenModelEditorTest, ANodeWithoutAModelRendererIsRefusedBeforeAnythingIsWritten) {
        const auto accepted = AcceptModelForControl(variant, "rook", plain);
        ASSERT_FALSE(accepted.has_value());
        EXPECT_EQ(accepted.error().code, "artgen_accept_failed");
        EXPECT_FALSE(PathExists(folder / "assets" / "artgen"));
    }

    TEST_F(ArtGenModelEditorTest, KeepMarksTheRecordOfTheModel) {
        ASSERT_TRUE(AcceptModelForControl(variant, "rook", nullptr).has_value());
        const auto kept = KeepForControl("model", "rook", 7, "2026-12-14T10:00:00Z");
        ASSERT_TRUE(kept.has_value()) << kept.error().message.c_str();
        const JsonDoc record(ReadFile(folder / "assets" / "artgen" / "rook.artgen.json"));
        EXPECT_TRUE(record.Root().Find("kept").has_value());
        EXPECT_TRUE(record.Root().Find("accepted").has_value());
    }

}  // namespace BECore::Tests
