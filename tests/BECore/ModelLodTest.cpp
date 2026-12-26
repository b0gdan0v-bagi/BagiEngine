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
#include <cmath>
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

    TEST(ModelLodTest, EveryLevelOfANodeIsGivenWithTheSizesItIsDrawnBetween) {
        const ModelData model = Require(ImportNodes(R"({"mesh":0,"extensions":{"MSFT_lod":{"ids":[1,2]}},"extras":{"MSFT_screencoverage":[0.5,0.2,0.1]}},{"mesh":1},{"mesh":2},{"mesh":1})"));
        const Drawn drawn(model);
        ASSERT_TRUE(drawn.data);
        const Vector<Mat4> world(model.nodes.size(), Mat4::Identity());
        Vector<ModelLevelPart> parts;

        drawn.data->AppendLevels(model, {world.data(), world.size()}, {}, Mat4::Identity(), parts);

        const auto expectPart = [&](size_t index, size_t mesh, uint32_t level, float nearScreenSize, float farScreenSize) {
            const ModelLevelPart& part = At(parts, index);
            EXPECT_EQ(part.instance.mesh, drawn.Rigid(mesh)) << index;
            EXPECT_EQ(part.instance.fade, 0.0f) << index;
            EXPECT_EQ(part.level, level) << index;
            EXPECT_EQ(part.nearScreenSize, nearScreenSize) << index;
            EXPECT_EQ(part.farScreenSize, farScreenSize) << index;
        };
        ASSERT_EQ(parts.size(), 4u);
        expectPart(0, 0, 0, 0.0f, 0.5f);
        expectPart(1, 1, 1, 0.5f, 0.2f);
        expectPart(2, 2, 2, 0.2f, 0.1f);
        expectPart(3, 1, 0, 0.0f, 0.0f);
    }

    TEST(ModelLodTest, ALevelThatNoSizeOnScreenAsksForIsNotGiven) {
        const auto levelsOf = [](StringView coverage) {
            const ModelData model =
                Require(ImportNodes(Format(R"({{"mesh":0,"extensions":{{"MSFT_lod":{{"ids":[1,2]}}}},"extras":{{"MSFT_screencoverage":{}}}}},{{"mesh":1}},{{"mesh":2}})", coverage)));
            const Drawn drawn(model);
            const Vector<Mat4> world(model.nodes.size(), Mat4::Identity());
            Vector<ModelLevelPart> parts;
            if (drawn.data) {
                drawn.data->AppendLevels(model, {world.data(), world.size()}, {}, Mat4::Identity(), parts);
            }
            Vector<uint32_t> levels;
            for (const ModelLevelPart& part : parts) {
                levels.push_back(part.level);
            }
            return levels;
        };

        EXPECT_EQ(levelsOf("[0.5,0.5,0]"), (Vector<uint32_t>{0, 2}));
        // Level 1 takes every smaller size; a bound of 0 would give level 2 every size
        EXPECT_EQ(levelsOf("[0.5,0,0]"), (Vector<uint32_t>{0, 1}));
    }

    TEST(ModelLodTest, AnOpenLastLevelHasNoFarBoundAndItsOwnSizeIsNotRead) {
        const ModelData model = Require(ImportNodes(R"({"mesh":0,"extensions":{"MSFT_lod":{"ids":[1,2]}},"extras":{"MSFT_screencoverage":[0.5,0.2,0.2]}},{"mesh":1},{"mesh":2})"));
        const Drawn drawn(model);
        const Vector<Mat4> world(model.nodes.size(), Mat4::Identity());
        Vector<ModelLevelPart> parts;

        drawn.data->AppendLevels(model, {world.data(), world.size()}, {}, Mat4::Identity(), parts, true);

        // By its own size the last level would have none left, and a flat picture below the levels gives it one
        ASSERT_EQ(parts.size(), 3u);
        EXPECT_EQ(At(parts, 2).nearScreenSize, 0.2f);
        EXPECT_EQ(At(parts, 2).farScreenSize, 0.0f);
    }

    namespace {

        /// A model of three rigid triangles as the levels of one node, with the thresholds @p coverage, seen at a chosen size on screen
        struct Banded {
            explicit Banded(StringView coverage)
                : model(Require(ImportNodes(Format(R"({{"mesh":0,"extensions":{{"MSFT_lod":{{"ids":[1,2]}}}},"extras":{{"MSFT_screencoverage":{}}}}},{{"mesh":1}},{{"mesh":2}})", coverage)))),
                  drawn(model) {
                ResetToRest(model, pose);
                ComputeWorldMatrices(model, pose, world);
            }

            /// The instances from where the sphere around level 0 covers @p size of the picture's height
            Vector<MeshInstance> At(float size) const {
                return From(ViewOfSize(size));
            }

            [[nodiscard]] Camera3D ViewOfSize(float size) const {
                const Vec3 middle{0.5f, 0.5f, 0.0f};
                const float radius = std::sqrt(0.5f) * kMeshSides[0];
                return Before(middle, radius / (size * std::tan(Camera3D{}.fovYRadians * 0.5f)));
            }

            Vector<MeshInstance> From(const Camera3D& view, uint32_t levelSkip = 0) const {
                Vector<MeshInstance> instances;
                drawn.data->AppendInstances(model, {world.data(), world.size()}, {}, Mat4::Identity(), instances, &view, false, 0, levelSkip);
                return instances;
            }

            /// The share of the pixels that the level of mesh @p mesh keeps in @p instances
            float ShareOf(const Vector<MeshInstance>& instances, size_t mesh) const {
                for (const MeshInstance& instance : instances) {
                    if (instance.mesh == drawn.Rigid(mesh)) {
                        return instance.fade < 0.0f ? 1.0f + instance.fade : (instance.fade == 0.0f ? 1.0f : instance.fade);
                    }
                }
                return 0.0f;
            }

            ModelData model;
            Drawn drawn;
            ModelPose pose;
            Vector<Mat4> world;
        };

        constexpr float kShareTolerance = 1e-3f;

    }  // namespace

    TEST(ModelLodTest, ASkippedLevelIsNotDrawnAndTheFirstKeptOneTakesItsSizes) {
        const Banded banded("[0.5,0.2,0.1]");
        const auto expectAlone = [&](float size, uint32_t levelSkip, size_t mesh) {
            const Vector<MeshInstance> instances = banded.From(banded.ViewOfSize(size), levelSkip);
            ASSERT_EQ(instances.size(), 1u) << size << " skip " << levelSkip;
            EXPECT_EQ(instances[0].mesh, banded.drawn.Rigid(mesh)) << size << " skip " << levelSkip;
            EXPECT_EQ(instances[0].fade, 0.0f) << size << " skip " << levelSkip;
        };
        // Above, in and below the band of the skipped level's threshold
        expectAlone(1.0f, 1, 1);
        expectAlone(0.5f, 1, 1);
        expectAlone(0.3f, 1, 1);
        // The borders past the first kept level are as before
        EXPECT_EQ(banded.From(banded.ViewOfSize(0.2f), 1).size(), 2u);
        expectAlone(0.15f, 1, 2);
        expectAlone(1.0f, 2, 2);
        expectAlone(1.0f, 9, 2);
        // The size a model is dropped at is not moved
        EXPECT_TRUE(banded.From(banded.ViewOfSize(0.05f), 9).empty());

        Vector<MeshInstance> instances;
        banded.drawn.data->AppendInstances(banded.model, {banded.world.data(), banded.world.size()}, {}, Mat4::Identity(), instances, nullptr, false, 0, 1);
        ASSERT_EQ(instances.size(), 1u);
        EXPECT_EQ(instances[0].mesh, banded.drawn.Rigid(1));
    }

    TEST(ModelLodTest, ALevelThatNoSizeAsksForIsNotWhereASkipEnds) {
        // Level 2 has no size of its own, so the last level of the node that is drawn at all is level 1
        const Banded banded("[0.5,0,0]");

        const Vector<MeshInstance> instances = banded.From(banded.ViewOfSize(1.0f), 2);

        ASSERT_EQ(instances.size(), 1u);
        EXPECT_EQ(instances[0].mesh, banded.drawn.Rigid(1));
    }

    TEST(ModelLodTest, AMotionIdStaysWithItsNodeOverTheLevelsAndTheTwoOfAFadeDiffer) {
        const Banded banded("[0.5,0.2,0.1]");
        constexpr uint32_t kOwner = 3;
        const auto idsAt = [&banded](float size) {
            const Camera3D view = banded.ViewOfSize(size);
            Vector<MeshInstance> instances;
            banded.drawn.data->AppendInstances(banded.model, {banded.world.data(), banded.world.size()}, {}, Mat4::Identity(), instances, &view, false, kOwner);
            Vector<uint64_t> ids;
            for (const MeshInstance& instance : instances) {
                EXPECT_NE(instance.motionId, 0u);
                ids.push_back(instance.motionId);
            }
            return ids;
        };

        const Vector<uint64_t> fine = idsAt(2.0f);
        const Vector<uint64_t> between = idsAt(0.52f);
        const Vector<uint64_t> coarse = idsAt(0.3f);

        ASSERT_EQ(fine.size(), 1u);
        ASSERT_EQ(between.size(), 2u);
        ASSERT_EQ(coarse.size(), 1u);
        EXPECT_EQ(between[0], fine[0]);
        EXPECT_NE(between[1], between[0]);
        EXPECT_EQ(coarse[0], fine[0]) << "another level of the same thing";
        const Vector<MeshInstance> unnamed = banded.At(2.0f);
        EXPECT_EQ(At(unnamed, 0).motionId, 0u) << "no owner, no id";
    }

    TEST(ModelLodTest, InsideTheBandOfAThresholdBothLevelsAreDrawnWithComplementaryFades) {
        const Banded banded("[0.5,0.2,0.1]");
        const Vector<MeshInstance> middle = banded.At(0.52f);
        ASSERT_EQ(middle.size(), 2u);
        EXPECT_EQ(middle[0].mesh, banded.drawn.Rigid(0));
        EXPECT_EQ(middle[1].mesh, banded.drawn.Rigid(1));
        EXPECT_NEAR(middle[0].fade, 0.7f, kShareTolerance);
        EXPECT_EQ(middle[1].fade, -middle[0].fade);

        const Vector<MeshInstance> lower = banded.At(0.19f);
        ASSERT_EQ(lower.size(), 2u);
        EXPECT_EQ(lower[0].mesh, banded.drawn.Rigid(1));
        EXPECT_EQ(lower[1].mesh, banded.drawn.Rigid(2));
        EXPECT_NEAR(lower[0].fade, 0.25f, kShareTolerance);
    }

    TEST(ModelLodTest, BesideABandOneLevelIsDrawnSolidAsIsEveryViewWithoutASize) {
        const Banded banded("[0.5,0.2,0.1]");
        const auto expectSolid = [&](const Vector<MeshInstance>& instances, size_t mesh) {
            ASSERT_EQ(instances.size(), 1u) << mesh;
            EXPECT_EQ(instances[0].mesh, banded.drawn.Rigid(mesh));
            EXPECT_EQ(instances[0].fade, 0.0f);
        };
        expectSolid(banded.At(0.56f), 0);
        expectSolid(banded.At(0.44f), 1);
        expectSolid(banded.At(0.23f), 1);
        expectSolid(banded.At(0.17f), 2);
        Camera3D nowhere;
        nowhere.position.x = std::numeric_limits<float>::quiet_NaN();
        expectSolid(banded.From(nowhere), 0);
    }

    TEST(ModelLodTest, AtTheEndsOfABandTheShareReachesAllAndNothing) {
        const Banded banded("[0.5,0.2,0.1]");
        EXPECT_NEAR(banded.ShareOf(banded.At(0.5499f), 0), 1.0f, 2.0f * kShareTolerance);
        EXPECT_NEAR(banded.ShareOf(banded.At(0.4501f), 0), 0.0f, 2.0f * kShareTolerance);
    }

    TEST(ModelLodTest, ALastThresholdAboveZeroFadesTheModelToNothing) {
        const Banded banded("[0.5,0.2,0.1]");
        const Vector<MeshInstance> going = banded.At(0.095f);
        ASSERT_EQ(going.size(), 1u);
        EXPECT_EQ(going[0].mesh, banded.drawn.Rigid(2));
        EXPECT_NEAR(going[0].fade, 0.25f, kShareTolerance);
        EXPECT_TRUE(banded.At(0.089f).empty());
    }

    TEST(ModelLodTest, BandsThatWouldOverlapAreCutSoThatTheSharesStayWholeAndContinuous) {
        // The thresholds are closer than the margin of either
        const Banded banded("[0.5,0.48,0.2]");
        constexpr float kStep = 0.0005f;
        // The narrowest band, from the middle between the two to the end of the lower one's margin
        constexpr float kNarrowest = 0.058f;
        Array<float, 3> before{};
        for (size_t i = 0; static_cast<float>(i) * kStep < 0.4f; ++i) {
            const float size = 0.25f + static_cast<float>(i) * kStep;
            const Vector<MeshInstance> instances = banded.At(size);
            ASSERT_LE(instances.size(), 2u) << size;
            Array<float, 3> shares{};
            float sum = 0.0f;
            for (size_t mesh = 0; mesh < shares.size(); ++mesh) {
                shares[mesh] = banded.ShareOf(instances, mesh);
                sum += shares[mesh];
                if (i != 0) {
                    EXPECT_NEAR(shares[mesh], before[mesh], 2.0f * kStep / kNarrowest) << size << " " << mesh;
                }
            }
            EXPECT_NEAR(sum, 1.0f, kShareTolerance) << size;
            before = shares;
        }
    }

    TEST(ModelLodTest, AnOverrideMaterialKeepsTheFade) {
        const Banded banded("[0.5,0.2,0.1]");
        Vector<MeshInstance> instances = banded.At(0.52f);
        ASSERT_EQ(instances.size(), 2u);
        const float fade = instances[0].fade;
        const IntrusivePtr<MaterialResource> material = MaterialResource::Create("painted.material.xml"_intern, MaterialAsset{});
        OverrideModelMaterials(*material, {instances.data(), instances.size()});

        EXPECT_EQ(instances[0].material.asset, material.Get());
        EXPECT_EQ(instances[0].fade, fade);
        EXPECT_EQ(instances[1].fade, -fade);
    }

}  // namespace BECore::Tests
