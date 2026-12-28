#include <BECore/Model/GltfImport.h>
#include <BECore/Model/ModelCheckCommand.h>
#include <Common/GlbBuilder.h>
#include <Common/JsonDoc.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <gtest/gtest.h>
#include <initializer_list>

namespace BECore::Tests {

    namespace {

        std::expected<Optional<String>, String> Parse(std::initializer_list<const char*> arguments) {
            Vector<String> list;
            for (const char* argument : arguments) {
                list.emplace_back(argument);
            }
            return ParseModelCheckArguments(list);
        }

        String WriteModel(const TestTempFolder& folder, const Vector<uint8_t>& bytes) {
            return folder.Write("model.glb", String(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        }

        double Number(const JsonDoc& doc, StringView key) {
            return Require(Require(doc.Root().Find(key)).AsDouble());
        }

    }  // namespace

    TEST(ModelCheckCommandTest, OnlyTheFlagWithOneFileIsARequest) {
        const auto none = Parse({"--control", "--check-models=a.glb"});
        ASSERT_TRUE(none.has_value());
        EXPECT_FALSE(none->has_value());

        const auto one = Parse({"--headless", "--check-model=dir/a.glb"});
        ASSERT_TRUE(one.has_value() && one->has_value());
        EXPECT_EQ(**one, "dir/a.glb");

        for (const auto& parsed : {Parse({"--check-model="}), Parse({"--check-model"}), Parse({"--check-model=a", "--check-model=b"})}) {
            ASSERT_FALSE(parsed.has_value());
            EXPECT_FALSE(parsed.error().empty());
        }
    }

    TEST(ModelCheckCommandTest, AReadFileIsAnsweredWithTheCountsOfWhatTheEngineHolds) {
        GlbBuilder glb;
        const uint32_t triangle = glb.Accessor<float>("VEC3", {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f});
        const uint32_t corners = glb.Accessor<float>("VEC3", {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f});
        const uint32_t indices = glb.Accessor<uint16_t>("SCALAR", {0, 1, 2, 0, 2, 3});
        // Without normals a vertex is not shared, so the indexed quad is held as six; the point primitive is skipped with a warning
        const String members = Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}}}},{{"attributes":{{"POSITION":{}}},"indices":{}}},)"
                                      R"({{"attributes":{{"POSITION":{}}},"mode":0}}]}}],"materials":[{{}}],"nodes":[{{}},{{}},{{}}],)"
                                      R"("skins":[{{"joints":[0]}},{{"joints":[1,2]}}])",
                                      triangle, corners, indices, triangle);
        const TestTempFolder folder("ModelCheck");

        const auto verdict = CheckModelFile(WriteModel(folder, glb.Build(members)));
        ASSERT_TRUE(verdict.has_value()) << verdict.error().c_str();
        EXPECT_EQ(verdict->exitCode, 0) << verdict->json.c_str();
        EXPECT_EQ(verdict->json.find('\n'), String::npos);

        const JsonDoc doc(verdict->json);
        EXPECT_EQ(Require(Require(doc.Root().Find("ok")).AsBool()), true) << verdict->json.c_str();
        EXPECT_EQ(Number(doc, "meshes"), 1);
        EXPECT_EQ(Number(doc, "vertices"), 9);
        EXPECT_EQ(Number(doc, "triangles"), 3);
        EXPECT_EQ(Number(doc, "materials"), 1);
        EXPECT_EQ(Number(doc, "images"), 0);
        EXPECT_EQ(Number(doc, "skins"), 2);
        EXPECT_EQ(Number(doc, "joints"), 2);
        EXPECT_EQ(Number(doc, "clips"), 0);
        EXPECT_EQ(Number(doc, "collisionParts"), 0);
        EXPECT_EQ(Require(doc.Root().Find("warnings")).Size(), 1u) << verdict->json.c_str();
    }

    TEST(ModelCheckCommandTest, CollisionPartsAreCountedAndTheirOwnMeshesAreNotPartOfTheShownModel) {
        GlbBuilder glb;
        const uint32_t triangle = glb.Accessor<float>("VEC3", {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f});
        // Mesh 0 is drawn and also stands as a part, mesh 1 is only two parts
        const String members = Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}}}}]}},{{"primitives":[{{"attributes":{{"POSITION":{}}}}}]}}],)"
                                      R"("nodes":[{{"mesh":0}},{{"name":"UCX_0","mesh":0}},{{"name":"UCX_1","mesh":1}},{{"name":"UCX_2","mesh":1}}])",
                                      triangle, triangle);
        const Vector<uint8_t> bytes = glb.Build(members);

        const std::expected<ModelReport, String> report = InspectModel({bytes.data(), bytes.size()});

        ASSERT_TRUE(report.has_value()) << report.error().c_str();
        EXPECT_EQ(report->counts.collisionParts, 3u);
        EXPECT_EQ(report->counts.meshes, 2u);
        EXPECT_EQ(report->counts.vertices, 3u);
        EXPECT_EQ(report->counts.triangles, 1u);
    }

    TEST(ModelCheckCommandTest, ALevelPastTheLastOneOfANodeCountsItsLastOne) {
        ModelData model;
        for (const size_t triangles : {4, 2, 1}) {
            ModelPrimitive primitive;
            primitive.mesh.indices.resize(triangles * 3);
            model.meshes.push_back(ModelMesh{{std::move(primitive)}, {}});
        }
        const auto node = [&model](uint32_t mesh) {
            ModelNode added;
            added.mesh = mesh;
            model.nodes.push_back(std::move(added));
            return static_cast<uint32_t>(model.nodes.size() - 1);
        };
        const uint32_t deep = node(0);
        const uint32_t shallow = node(0);
        node(1);  // no levels
        const uint32_t middle = node(1);
        const uint32_t low = node(2);
        model.nodes[middle].isLowerLevel = true;
        model.nodes[low].isLowerLevel = true;
        model.nodes[deep].lod = 0u;
        model.lods.push_back(ModelLod{{middle, low}, {0.5f, 0.25f, 0.1f}});
        model.nodes[shallow].lod = 1u;
        model.lods.push_back(ModelLod{{low}, {0.5f, 0.1f}});

        const Vector<ModelLevel> levels = CountModelLevels(model);
        ASSERT_EQ(levels.size(), 3u);
        EXPECT_EQ(At(levels, 0).triangles, 4u + 4u + 2u);
        EXPECT_EQ(At(levels, 1).triangles, 2u + 1u + 2u);
        EXPECT_EQ(At(levels, 2).triangles, 1u + 1u + 2u);
    }

    TEST(ModelCheckCommandTest, OneDeepNodeBesideManyShallowOnesIsCountedInLinearTime) {
        constexpr uint32_t kCount = 100000;
        ModelData model;
        ModelPrimitive primitive;
        primitive.mesh.indices.resize(3);
        model.meshes.push_back(ModelMesh{{std::move(primitive)}, {}});
        ModelNode node;
        node.mesh = 0u;
        model.nodes.resize(kCount, node);
        ModelNode level = node;
        level.isLowerLevel = true;
        model.nodes.push_back(std::move(level));
        model.nodes.front().lod = 0u;
        model.lods.push_back(ModelLod{Vector<uint32_t>(kCount, kCount), Vector<float>(kCount + 1, 0.0f)});

        const Vector<ModelLevel> levels = CountModelLevels(model);
        ASSERT_EQ(levels.size(), kCount + 1u);
        EXPECT_EQ(At(levels, kCount).triangles, kCount);
    }

    TEST(ModelCheckCommandTest, ARefusedFileIsAnsweredWithTheSentenceOfTheImport) {
        const Vector<uint8_t> bytes = GlbBuilder().Build(R"("extensionsRequired":["KHR_draco_mesh_compression"])");
        const auto imported = ImportGlb({bytes.data(), bytes.size()});
        ASSERT_FALSE(imported.has_value());
        const TestTempFolder folder("ModelCheck");

        const auto verdict = CheckModelFile(WriteModel(folder, bytes));
        ASSERT_TRUE(verdict.has_value()) << verdict.error().c_str();
        EXPECT_EQ(verdict->exitCode, kModelCheckExitRefused);

        const JsonDoc doc(verdict->json);
        EXPECT_EQ(Require(Require(doc.Root().Find("ok")).AsBool()), false) << verdict->json.c_str();
        String error;
        ASSERT_TRUE(Require(doc.Root().Find("error")).ReadText(error)) << verdict->json.c_str();
        EXPECT_EQ(error, imported.error());
    }

    TEST(ModelCheckCommandTest, InspectModelGivesTheCountsAndWarningsOfBytes) {
        GlbBuilder glb;
        const uint32_t triangle = glb.Accessor<float>("VEC3", {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f});
        const String members = Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{0}}}}},{{"attributes":{{"POSITION":{0}}},"mode":0}}]}}])", triangle);
        const Vector<uint8_t> bytes = glb.Build(members);

        const auto report = InspectModel({bytes.data(), bytes.size()});
        ASSERT_TRUE(report.has_value()) << report.error().c_str();
        EXPECT_EQ(report->counts.meshes, 1u);
        EXPECT_EQ(report->counts.triangles, 1u);
        EXPECT_EQ(report->warnings.size(), 1u);
    }

    TEST(ModelCheckCommandTest, InspectModelRefusesWithTheSentenceOfTheImport) {
        const Vector<uint8_t> bytes = GlbBuilder().Build(R"("extensionsRequired":["KHR_draco_mesh_compression"])");
        const auto imported = ImportGlb({bytes.data(), bytes.size()});
        ASSERT_FALSE(imported.has_value());

        const auto report = InspectModel({bytes.data(), bytes.size()});
        ASSERT_FALSE(report.has_value());
        EXPECT_EQ(report.error(), imported.error());
    }

    TEST(ModelCheckCommandTest, AFileThatCannotBeReadHasNoVerdict) {
        const TestTempFolder folder("ModelCheck");
        const String missing = folder.PathOf("missing.glb");

        EXPECT_FALSE(CheckModelFile(missing).has_value());
        EXPECT_EQ(RunModelCheckCommand(missing), kModelCheckExitUsage);
    }

}  // namespace BECore::Tests
