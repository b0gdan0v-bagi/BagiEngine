// Levels of detail of a model (`MSFT_lod`): what is read of a file, who sees only level 0, and which level is drawn

#include <BECore/Model/GltfImport.h>
#include <BECore/Model/GltfLods.h>
#include <BECore/Model/ModelPickBounds.h>
#include <BECore/Model/ModelPose.h>
#include <BECore/Model/ModelRenderData.h>
#include <Common/GlbBuilder.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/TestText.h>
#include <gtest/gtest.h>
#include <limits>
#include <numbers>

namespace BECore::Tests {

    namespace {

        /// The sides of the triangles of meshes 0, 1 and 2: how far each reaches from its node
        constexpr Array<float, 3> kMeshSides{1.0f, 10.0f, 100.0f};

        /// The file of one rigid triangle per side of kMeshSides and the nodes @p nodes (`{...},{...}`)
        std::expected<ModelData, String> ImportNodes(StringView nodes, StringView members = {}) {
            GlbBuilder builder;
            String meshes;
            for (const float side : kMeshSides) {
                const uint32_t positions = builder.Accessor<float>("VEC3", {0.0f, 0.0f, 0.0f, side, 0.0f, 0.0f, 0.0f, side, 0.0f});
                AppendFormat(meshes, R"({}{{"primitives":[{{"attributes":{{"POSITION":{}}}}}]}})", meshes.empty() ? "" : ",", positions);
            }
            String json = Format(R"("meshes":[{}],"nodes":[{}])", meshes, nodes);
            if (!members.empty()) {
                json += ",";
                json.append(members.data(), members.size());
            }
            const Vector<uint8_t> file = builder.Build(json);
            return ImportGlb({file.data(), file.size()});
        }

        void ExpectRefused(StringView nodes, StringView why) {
            const std::expected<ModelData, String> model = ImportNodes(nodes);
            ASSERT_FALSE(model.has_value()) << String(nodes).c_str();
            EXPECT_TRUE(Contains(model.error(), why)) << model.error().c_str();
        }

        bool HasWarning(const ModelData& model, StringView part) {
            for (const String& warning : model.warnings) {
                if (Contains(warning, part)) {
                    return true;
                }
            }
            return false;
        }

        /// A renderer with a device and what a model is on it
        struct Drawn {
            explicit Drawn(const ModelData& model) {
                renderer.SetGpuDevice(New<RecordingGpuDevice>());
                std::expected<IntrusivePtr<ModelRenderData>, String> made = ModelRenderData::Create(renderer, model);
                if (!made) {
                    ADD_FAILURE() << made.error().c_str();
                    return;
                }
                data = std::move(*made);
            }

            const Mesh* Rigid(size_t mesh) const {
                return At(At(data->Meshes(), mesh), 0).rigid.Get();
            }

            RecordingRenderer renderer;
            IntrusivePtr<ModelRenderData> data;
        };

        /// A camera that looks along -Z from @p distance before @p point
        Camera3D Before(const Vec3& point, float distance) {
            Camera3D camera;
            camera.position = point + Vec3{0.0f, 0.0f, distance};
            camera.target = point;
            return camera;
        }

    }  // namespace

    TEST(ModelLodTest, ANodeNamesItsLevelsAndTheirScreenSizesByTheOrderOfTheModel) {
        // The level-0 node is a child of a later one, so the model's order is not the file's
        const ModelData model = Require(ImportNodes(R"({"mesh":1},{"mesh":0,"extensions":{"MSFT_lod":{"ids":[0,3]}},"extras":{"MSFT_screencoverage":[0.5,0.2,0.1]}},{"children":[1]},{"mesh":2})",
                                                    R"("extensionsUsed":["MSFT_lod"],"extensionsRequired":["MSFT_lod"])"));

        EXPECT_TRUE(model.warnings.empty()) << model.warnings.front().c_str();
        ASSERT_EQ(model.lods.size(), 1u);
        const ModelNode& shown = At(model.nodes, 3);
        EXPECT_EQ(shown.lod, Optional<uint32_t>(0));
        EXPECT_FALSE(shown.isLowerLevel);
        const ModelLod& lod = At(model.lods, 0);
        ASSERT_EQ(lod.levels, (Vector<uint32_t>{0, 2}));
        EXPECT_EQ(At(model.nodes, 0).mesh, Optional<uint32_t>(1));
        EXPECT_EQ(At(model.nodes, 2).mesh, Optional<uint32_t>(2));
        EXPECT_TRUE(At(model.nodes, 0).isLowerLevel);
        EXPECT_TRUE(At(model.nodes, 2).isLowerLevel);
        EXPECT_FALSE(At(model.nodes, 1).isLowerLevel);
        EXPECT_EQ(lod.screenSizes, (Vector<float>{0.5f, 0.2f, 0.1f}));
    }

    TEST(ModelLodTest, WithoutACoverageListTheSizesAreTheDefaultsAndTheModelIsNeverDropped) {
        // `extras` belongs to whoever wrote it, so one of another kind is no list and no refusal
        const ModelData model = Require(ImportNodes(R"({"mesh":0,"extensions":{"MSFT_lod":{"ids":[1,2]}},"extras":"note"},{"mesh":1},{"mesh":2})"));

        EXPECT_TRUE(model.warnings.empty()) << model.warnings.front().c_str();
        EXPECT_EQ(At(model.lods, 0).screenSizes, (Vector<float>{kDefaultLodScreenSize, kDefaultLodScreenSize * kDefaultLodScreenSizeRatio, 0.0f}));
    }

    TEST(ModelLodTest, ALevelAndWhatIsBelowItAreNeitherDrawnNorPickedOnTheirOwn) {
        const ModelData model = Require(ImportNodes(R"({"mesh":0,"extensions":{"MSFT_lod":{"ids":[1]}}},{"mesh":1,"children":[2]},{"mesh":2})"));
        EXPECT_TRUE(At(model.nodes, 2).isLowerLevel);
        EXPECT_TRUE(HasWarning(model, "children"));

        ModelPose pose;
        ResetToRest(model, pose);
        Vector<Mat4> world;
        ComputeWorldMatrices(model, pose, world);
        const ModelBounds box = Require(ComputePosedBounds(model, ComputeMeshBounds(model), {world.data(), world.size()}, {}));
        EXPECT_EQ(box.max, Vec3(kMeshSides[0], kMeshSides[0], 0.0f));

        RecordingRenderer renderer;
        renderer.SetGpuDevice(New<RecordingGpuDevice>());
        const std::expected<IntrusivePtr<ModelRenderData>, String> made = ModelRenderData::Create(renderer, model);
        ASSERT_TRUE(made.has_value()) << made.error().c_str();
        const IntrusivePtr<ModelRenderData>& data = *made;
        Vector<MeshInstance> instances;
        data->AppendInstances(model, {world.data(), world.size()}, {}, Mat4::Identity(), instances);

        ASSERT_EQ(instances.size(), 1u);
        EXPECT_EQ(instances[0].mesh, At(At(data->Meshes(), 0), 0).rigid.Get());
        EXPECT_TRUE(At(At(data->Meshes(), 1), 0).rigid) << "a level's mesh is uploaded";
    }

    TEST(ModelLodTest, WhatALevelCannotShowIsAWarning) {
        const ModelData noMesh = Require(ImportNodes(R"({"extensions":{"MSFT_lod":{"ids":[1]}}},{"mesh":1})"));
        EXPECT_TRUE(HasWarning(noMesh, "without a mesh"));
        EXPECT_TRUE(noMesh.lods.empty());
        EXPECT_TRUE(At(noMesh.nodes, 1).isLowerLevel) << "what is listed stays hidden";

        const ModelData moved = Require(ImportNodes(R"({"mesh":0,"extensions":{"MSFT_lod":{"ids":[1]}}},{"mesh":1,"translation":[1,0,0]})"));
        EXPECT_TRUE(HasWarning(moved, "own transform"));
        EXPECT_EQ(moved.lods.size(), 1u);
        // The same place written as a matrix is no other transform
        const ModelData same = Require(ImportNodes(R"({"mesh":0,"translation":[1,0,0],"extensions":{"MSFT_lod":{"ids":[1]}}},{"mesh":1,"matrix":[1,0,0,0,0,1,0,0,0,0,1,0,1,0,0,1]})"));
        EXPECT_TRUE(same.warnings.empty()) << same.warnings.front().c_str();

        for (const StringView coverage : {"[0.5]", "[0.5,0.1,0]", "[0.1,0.2]", "[]"}) {
            const ModelData model = Require(ImportNodes(Format(R"({{"mesh":0,"extensions":{{"MSFT_lod":{{"ids":[1]}}}},"extras":{{"MSFT_screencoverage":{}}}}},{{"mesh":1}})", coverage)));
            EXPECT_TRUE(HasWarning(model, "MSFT_screencoverage")) << String(coverage).c_str();
            EXPECT_EQ(At(model.lods, 0).screenSizes, (Vector<float>{kDefaultLodScreenSize, 0.0f})) << String(coverage).c_str();
        }

        const ModelData material = Require(ImportNodes(R"({"mesh":0})", R"("materials":[{"extensions":{"MSFT_lod":{"ids":[0]}}}])"));
        EXPECT_TRUE(HasWarning(material, "on a material"));
    }

    TEST(ModelLodTest, AListThatCannotBeFollowedIsRefused) {
        ExpectRefused(R"({"mesh":0,"extensions":{"MSFT_lod":{"ids":[2]}}},{"mesh":1})", "not an index");
        ExpectRefused(R"({"mesh":0,"extensions":{"MSFT_lod":{"ids":[-1]}}},{"mesh":1})", "not an index");
        ExpectRefused(R"({"mesh":0,"extensions":{"MSFT_lod":{"ids":[0]}}})", "lists itself");
        // An ancestor, a level with levels of its own (whichever is listed first), two nodes that name each other
        ExpectRefused(R"({"mesh":1,"children":[1]},{"mesh":0,"extensions":{"MSFT_lod":{"ids":[0]}}})", "is itself a level");
        ExpectRefused(R"({"mesh":0,"extensions":{"MSFT_lod":{"ids":[1]}}},{"mesh":1,"extensions":{"MSFT_lod":{"ids":[2]}}},{"mesh":2})", "is itself a level");
        ExpectRefused(R"({"mesh":0,"extensions":{"MSFT_lod":{"ids":[2]}}},{"mesh":1,"extensions":{"MSFT_lod":{"ids":[0]}}},{"mesh":2})", "is itself a level");
        ExpectRefused(R"({"mesh":0,"extensions":{"MSFT_lod":{"ids":[1]}}},{"mesh":1,"extensions":{"MSFT_lod":{"ids":[0]}}})", "is itself a level");

        ExpectRefused(R"({"mesh":0,"extensions":5})", "'extensions' is not an object");
        ExpectRefused(R"({"mesh":0,"extensions":{"MSFT_lod":[1]}})", "'MSFT_lod' is not an object");
        ExpectRefused(R"({"mesh":0,"extensions":{"MSFT_lod":{"ids":1}}})", "'ids' is not an array");
        ExpectRefused(R"({"mesh":0,"extensions":{"MSFT_lod":{"ids":[1]}},"extras":{"MSFT_screencoverage":0.5}},{"mesh":1})", "not an array");
        ExpectRefused(R"({"mesh":0,"extensions":{"MSFT_lod":{"ids":[1]}},"extras":{"MSFT_screencoverage":["a",0]}},{"mesh":1})", "finite");
        ExpectRefused(R"({"mesh":0,"extensions":{"MSFT_lod":{"ids":[1]}},"extras":{"MSFT_screencoverage":[1e39,0]}},{"mesh":1})", "finite");
    }

    TEST(ModelLodTest, AnExtensionRequiredBesideTheLevelsIsStillRefused) {
        const std::expected<ModelData, String> model = ImportNodes(R"({"mesh":0})", R"("extensionsRequired":["MSFT_lod","KHR_draco_mesh_compression"])");

        ASSERT_FALSE(model.has_value());
        EXPECT_TRUE(Contains(model.error(), "KHR_draco_mesh_compression")) << model.error().c_str();
    }

    TEST(ModelLodTest, TheScreenSizeIsTheShareOfTheHeightThatASphereCovers) {
        Camera3D camera;
        camera.position = {0.0f, 0.0f, 10.0f};
        camera.fovYRadians = std::numbers::pi_v<float> * 0.5f;  // at a distance d the picture is 2 d high

        EXPECT_NEAR(camera.ScreenSize({}, 2.0f), 0.2f, 1e-6f);
        // Beside the view as before it: the direction is not asked
        EXPECT_NEAR(camera.ScreenSize({0.0f, 10.0f, 10.0f}, 2.0f), 0.2f, 1e-6f);
        EXPECT_EQ(camera.ScreenSize({0.0f, 0.0f, 9.0f}, 2.0f), std::numeric_limits<float>::max()) << "the camera is inside";
    }

    TEST(ModelLodTest, TheSizeOnScreenChoosesTheLevelAndBelowTheLastNothingIsDrawn) {
        const ModelData model =
            Require(ImportNodes(R"({"mesh":0,"translation":[3,0,0],"extensions":{"MSFT_lod":{"ids":[1,2]}},"extras":{"MSFT_screencoverage":[0.5,0.2,0.1]}},{"mesh":1},{"mesh":2})"));
        const Drawn drawn(model);
        ASSERT_TRUE(drawn.data);
        ModelPose pose;
        ResetToRest(model, pose);
        Vector<Mat4> world;
        ComputeWorldMatrices(model, pose, world);
        const auto append = [&](const Camera3D* view, const Mat4& modelMatrix) {
            Vector<MeshInstance> instances;
            drawn.data->AppendInstances(model, {world.data(), world.size()}, {}, modelMatrix, instances, view);
            return instances;
        };
        // The box of level 0 is (3, 0, 0) to (4, 1, 0); from d before its middle its size is about 1.22 / d
        const Vec3 middle{3.5f, 0.5f, 0.0f};
        const auto expectDrawn = [&](float distance, size_t mesh) {
            const Camera3D view = Before(middle, distance);
            const Vector<MeshInstance> instances = append(&view, Mat4::Identity());
            ASSERT_EQ(instances.size(), 1u) << distance;
            EXPECT_EQ(instances[0].mesh, drawn.Rigid(mesh)) << distance;
            EXPECT_EQ(instances[0].model.TransformPoint({}), Vec3(3.0f, 0.0f, 0.0f)) << "at the place of level 0, from " << distance;
        };
        expectDrawn(0.1f, 0);
        expectDrawn(2.0f, 0);
        expectDrawn(4.0f, 1);
        expectDrawn(8.0f, 2);

        const Camera3D far = Before(middle, 20.0f);
        EXPECT_TRUE(append(&far, Mat4::Identity()).empty());
        ASSERT_EQ(append(nullptr, Mat4::Identity()).size(), 1u);
        EXPECT_EQ(append(nullptr, Mat4::Identity())[0].mesh, drawn.Rigid(0));
        // The size is the model's in the world: ten times as large it fills the same view from there
        const Camera3D farFromLarge = Before(middle * 10.0f, 20.0f);
        const Vector<MeshInstance> large = append(&farFromLarge, Mat4::Scale({10.0f, 10.0f, 10.0f}));
        ASSERT_EQ(large.size(), 1u);
        EXPECT_EQ(large[0].mesh, drawn.Rigid(0));
    }

    TEST(ModelLodTest, ASkinnedModelIsMeasuredInItsPoseAndItsLevelTakesItsOwnSkin) {
        ModelData model;
        for (uint32_t i = 0; i < 2; ++i) {
            ModelPrimitive primitive;
            primitive.mesh.vertices.resize(3);
            primitive.mesh.vertices[1].position = {1.0f, 0.0f, 0.0f};
            primitive.mesh.vertices[2].position = {0.0f, 1.0f, 0.0f};
            primitive.mesh.indices = {0, 1, 2};
            primitive.influences.resize(3, ModelSkinInfluence{{0, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f}});
            model.meshes.push_back(ModelMesh{{std::move(primitive)}, {}});
            ModelNode node;
            node.mesh = i;
            node.skin = i;
            model.nodes.push_back(std::move(node));
        }
        model.skins.resize(2);
        model.nodes[0].lod = 0u;
        model.nodes[1].isLowerLevel = true;
        model.lods.push_back(ModelLod{{1}, {0.5f, 0.0f}});
        const Drawn drawn(model);
        ASSERT_TRUE(drawn.data);
        const Vector<Mat4> world(2, Mat4::Identity());
        const Camera3D view = Before({0.5f, 0.5f, 0.0f}, 2.0f);
        Vector<MeshInstance> instances;
        const auto append = [&](const Vector<Vector<Mat4>>& palettes) {
            instances.clear();
            drawn.data->AppendInstances(model, {world.data(), world.size()}, {palettes.data(), palettes.size()}, Mat4::Identity(), instances, &view);
        };

        const Vector<Vector<Mat4>> rest{{Mat4::Identity()}, {Mat4::Identity()}};
        append(rest);
        ASSERT_EQ(instances.size(), 1u);
        EXPECT_EQ(instances[0].mesh, At(At(drawn.data->Meshes(), 0), 0).skinned.Get());

        // The joint of level 0 takes it far away, where the other level stands for it
        const Vector<Vector<Mat4>> gone{{Mat4::Translation({0.0f, 0.0f, -50.0f})}, {Mat4::Identity()}};
        append(gone);
        ASSERT_EQ(instances.size(), 1u);
        EXPECT_EQ(instances[0].mesh, At(At(drawn.data->Meshes(), 1), 0).skinned.Get());
        EXPECT_EQ(instances[0].joints.data(), gone[1].data());
    }

}  // namespace BECore::Tests
