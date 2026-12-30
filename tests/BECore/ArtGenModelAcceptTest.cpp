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
#include <Common/ArtGenTestSupport.h>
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
#include <Widgets/ArtGen/Model3D/ArtGenNotices.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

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

        ArtGenAttribution Attribution(StringView title, StringView licence = "CC-BY-4.0") {
            return ArtGenAttribution{String(title), String("Jane Doe"), String("https://example.com/rook"), String(licence)};
        }

        /// A provenance with an `attribution` of @p licence
        String StockRecord(StringView licence) {
            return Format(R"({{"seed": 0, "attribution": {{"title": "Old rook", "author": "Jane Doe", "source": "https://example.com/rook", "licence": "{}"}}}})", licence);
        }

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
            WriteFile(source, MakeTriangleModelBytes(2));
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

        const JsonDoc record(ReadFile(folder / "assets" / "artgen" / "rook.glb.artgen.json"));
        EXPECT_EQ(Require(Require(record.Root().Find("seed")).AsDouble()), 7) << "the generation's record stays";
        const JsonView accepted = Require(record.Root().Find("accepted"));
        String model;
        ASSERT_TRUE(Require(accepted.Find("model")).ReadText(model));
        EXPECT_EQ(model, kRookPath);
        EXPECT_EQ(Require(Require(accepted.Find("vertices")).AsDouble()), 6);
    }

    TEST_F(ArtGenModelAcceptTest, TheTrianglesOfAModelWithLevelsAreLevelZeros) {
        const float positions[] = {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f};
        GlbBuilder glb;
        const uint32_t full = glb.Accessor<float>("VEC3", Span<const float>(positions, 18));
        const uint32_t low = glb.Accessor<float>("VEC3", Span<const float>(positions, 9));
        const Vector<uint8_t> bytes =
            glb.Build(Format(R"("extensionsUsed":["MSFT_lod"],"meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}}}}]}},{{"primitives":[{{"attributes":{{"POSITION":{}}}}}]}}],)"
                             R"("nodes":[{{"mesh":0,"extensions":{{"MSFT_lod":{{"ids":[1]}}}}}},{{"mesh":1}}],"scenes":[{{"nodes":[0]}}],"scene":0)",
                             full, low));
        WriteFile(source, StringView(reinterpret_cast<const char*>(bytes.data()), bytes.size()));

        const auto written = WriteModelIntoAssets(source, provenance, folder / "assets", "rook");

        ASSERT_TRUE(written.has_value()) << written.error().c_str();
        EXPECT_EQ(written->counts.triangles, 3u);
        EXPECT_EQ(written->levelZeroTriangles, 2u);
        const JsonDoc record(ReadFile(folder / "assets" / "artgen" / "rook.glb.artgen.json"));
        EXPECT_EQ(Require(Require(Require(record.Root().Find("accepted")).Find("triangles")).AsDouble()), 2);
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

    TEST_F(ArtGenModelAcceptTest, ACcByFileGetsARowInTheGamesNoticesAndAFileWithoutOneLosesIt) {
        const Path notices = folder / "THIRD_PARTY_NOTICES.md";
        ASSERT_TRUE(WriteModelIntoAssets(source, provenance, folder / "assets", "rook").has_value());
        EXPECT_FALSE(PathExists(notices)) << "a generated model adds no file";

        WriteFile(provenance, StockRecord("CC-BY-4.0"));
        ASSERT_TRUE(WriteModelIntoAssets(source, provenance, folder / "assets", "rook").has_value());
        EXPECT_EQ(ReadFile(notices), "# Third-party notices\n\n## Models\n\n| Path | Component | Version | Licence | Licence file | In a game |\n"
                                     "|------|-----------|---------|---------|--------------|-----------|\n"
                                     "| `assets/artgen/rook.glb` | \"Old rook\" by Jane Doe, https://example.com/rook | - | CC BY 4.0, https://creativecommons.org/licenses/by/4.0/ | "
                                     "none, the licence is at the address | ships |\n");

        WriteFile(provenance, StockRecord("CC0-1.0"));
        ASSERT_TRUE(WriteModelIntoAssets(source, provenance, folder / "assets", "rook").has_value());
        EXPECT_EQ(ReadFile(notices).find("rook.glb"), String::npos) << "the row went with the file it was for";
    }

    TEST_F(ArtGenModelAcceptTest, AnAttributionThatIsNotTakenWritesNothing) {
        for (const StringView licence : {StringView("CC-BY-NC-4.0"), StringView("CC-BY-4.0 |"), StringView("")}) {
            WriteFile(provenance, StockRecord(licence));
            EXPECT_FALSE(WriteModelIntoAssets(source, provenance, folder / "assets", "rook").has_value()) << String(licence).c_str();
        }
        const auto refused = ReadArtGenAttribution(JsonDoc(R"({"title": "a", "author": "b", "source": "c", "licence": "MIT"})"));
        ASSERT_FALSE(refused.has_value());
        EXPECT_EQ(refused.error(), "the licence 'MIT' is not taken: CC0-1.0, CC-BY-3.0 and CC-BY-4.0 are");
        WriteFile(provenance, R"({"attribution": {"title": "a`b", "author": "c", "source": "d", "licence": "CC-BY-4.0"}})");
        EXPECT_FALSE(WriteModelIntoAssets(source, provenance, folder / "assets", "rook").has_value());
        EXPECT_FALSE(PathExists(folder / "assets" / "artgen"));
        EXPECT_FALSE(PathExists(folder / "THIRD_PARTY_NOTICES.md"));
    }

    TEST_F(ArtGenModelAcceptTest, ARecordThatDoesNotReadStopsTheAcceptAndKeepsTheFilesRow) {
        WriteFile(provenance, StockRecord("CC-BY-4.0"));
        const auto first = WriteModelIntoAssets(source, provenance, folder / "assets", "rook");
        ASSERT_TRUE(first.has_value()) << first.error().c_str();
        const String notices = ReadFile(folder / kArtGenNoticesFile);
        const Vector<uint8_t> model = ReadFileBytes(first->modelFile);
        const String record = ReadFile(first->provenanceFile);
        WriteFile(source, MakeTriangleModelBytes(5));

        const auto expectRefused = [&](const char* what) {
            const auto again = WriteModelIntoAssets(source, provenance, folder / "assets", "rook");
            ASSERT_FALSE(again.has_value()) << what;
            EXPECT_NE(again.error().find("rook_7.artgen.json"), String::npos) << again.error().c_str();
            EXPECT_EQ(ReadFileBytes(first->modelFile), model) << what;
            EXPECT_EQ(ReadFile(folder / kArtGenNoticesFile), notices) << what;
            EXPECT_EQ(ReadFile(first->provenanceFile), record) << what;
        };
        WriteFile(provenance, R"({"seed": 0, "attribution": )");
        expectRefused("broken");
        RemoveFileIfPresent(provenance);
        expectRefused("gone");
    }

    TEST_F(ArtGenModelAcceptTest, AModelInOtherLettersIsRefusedBeforeAnythingIsWritten) {
        WriteFile(provenance, StockRecord("CC-BY-4.0"));
        const auto first = WriteModelIntoAssets(source, provenance, folder / "assets", "Rook");
        ASSERT_TRUE(first.has_value()) << first.error().c_str();
        const String notices = ReadFile(folder / kArtGenNoticesFile);
        const Vector<uint8_t> model = ReadFileBytes(first->modelFile);
        const String record = ReadFile(first->provenanceFile);
        WriteFile(source, MakeTriangleModelBytes(5));

        const auto refused = WriteModelIntoAssets(source, provenance, folder / "assets", "rook");

        ASSERT_FALSE(refused.has_value());
        EXPECT_NE(refused.error().find("'Rook.glb'"), String::npos) << refused.error().c_str();
        EXPECT_EQ(ReadFileBytes(first->modelFile), model);
        EXPECT_EQ(ReadFile(first->provenanceFile), record);
        EXPECT_EQ(ReadFile(folder / kArtGenNoticesFile), notices);
    }

    TEST(ArtGenNoticesTest, ARowIsAddedReplacedAndRemovedAndAllOtherTextStays) {
        constexpr StringView kOwn = "# Notices\r\n\r\n## Models\r\n\r\n| Path | Component | Version | Licence | Licence file | In a game |\r\n|---|---|---|---|---|---|\r\n"
                                    "| `assets/a.glb` | A | - | L | F | ships |\r\n\r\nA note.\r\n\r\n## Fonts\r\n\r\n| `assets/f.ttf` | F | 1 | OFL | `f.txt` | ships |\r\n";
        const String added = EditArtGenNotices(kOwn, "assets/artgen/rook.glb", Attribution("Old rook"));
        const size_t first = added.find("`assets/a.glb`");
        const size_t row = added.find("`assets/artgen/rook.glb`");
        ASSERT_NE(row, String::npos);
        EXPECT_GT(row, first) << "at the end of the table of models";
        EXPECT_LT(row, added.find("A note."));

        const String replaced = EditArtGenNotices(StringView(added), "assets/artgen/rook.glb", Attribution("New rook", "CC-BY-3.0"));
        EXPECT_EQ(replaced.find("Old rook"), String::npos);
        EXPECT_NE(replaced.find("\"New rook\""), String::npos);
        EXPECT_NE(replaced.find("by/3.0/"), String::npos);

        EXPECT_EQ(EditArtGenNotices(StringView(replaced), "assets/artgen/rook.glb", std::nullopt), String(kOwn));
        EXPECT_EQ(EditArtGenNotices(kOwn, "assets/artgen/rook.glb", std::nullopt), String(kOwn));
    }

    TEST(ArtGenNoticesTest, AFileWithoutATableOfModelsGetsOneAtItsEnd) {
        const String edited = EditArtGenNotices("# Notices\n\n## Fonts\n\n| `a.ttf` | A | 1 | OFL | `a.txt` | ships |\n", "assets/artgen/rook.glb", Attribution("Rook"));
        const size_t heading = edited.find("\n\n## Models\n\n| Path |");
        ASSERT_NE(heading, String::npos) << edited.c_str();
        EXPECT_GT(heading, edited.find("`a.ttf`"));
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
            _manager = LoadTestScenes(deserializer);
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

        WriteFile(source, MakeTriangleModelBytes(5));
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
        const JsonDoc record(ReadFile(folder / "assets" / "artgen" / "rook.glb.artgen.json"));
        EXPECT_TRUE(record.Root().Find("kept").has_value());
        EXPECT_TRUE(record.Root().Find("accepted").has_value());
    }

    TEST_F(ArtGenModelEditorTest, TheAppsFileIsTheVariantUntilAnotherRecordOfTheNameReplacesIt) {
        ASSERT_TRUE(AcceptModelForControl(variant, "rook", nullptr).has_value());
        const Optional<bool> accepted = IsInstalledForControl("model", "rook", provenance.View());
        ASSERT_TRUE(accepted.has_value());
        EXPECT_TRUE(*accepted);
        EXPECT_FALSE(IsInstalledForControl("model", "knight", provenance.View()).has_value()) << "no file of the name";

        const Path other = folder / "out" / "other_7.artgen.json";
        WriteFile(other, R"({"seed": 7, "subject": "tower"})");
        const Optional<bool> replaced = IsInstalledForControl("model", "rook", other.View());
        ASSERT_TRUE(replaced.has_value());
        EXPECT_FALSE(*replaced);
    }

}  // namespace BECore::Tests
