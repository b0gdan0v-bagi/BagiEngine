// Levels of detail written into a `.glb`: what the engine reads of the result, what of the file stays, and what is refused

#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Model/GlbContainer.h>
#include <BECore/Model/GltfImport.h>
#include <BECore/Model/GltfLodWriter.h>
#include <BECore/Model/GltfLods.h>
#include <BECore/SyntheticTree.h>
#include <Common/GlbBuilder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TestText.h>
#include <cmath>
#include <cstring>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr TreeShape kShape;
        constexpr uint32_t kTrunkTriangles = kShape.TrunkTriangles();
        constexpr uint32_t kCrownTriangles = kShape.CrownTriangles();

        /// A tube weighted to the lower joint below the middle and to the upper one above it
        Vector<uint8_t> SkinnedTube() {
            const TreeGeometry tube = MakeTrunk(kShape);
            Vector<uint8_t> joints;
            Vector<float> weights;
            for (size_t i = 0; i < tube.positions.size() / 3; ++i) {
                joints.push_back(tube.positions[3 * i + 1] > 1.0f ? 1 : 0);
                for (size_t slot = 1; slot < kInfluencesPerVertex; ++slot) {
                    joints.push_back(0);
                }
                for (size_t slot = 0; slot < kInfluencesPerVertex; ++slot) {
                    weights.push_back(slot == 0 ? 1.0f : 0.0f);
                }
            }
            GlbBuilder builder;
            const uint32_t jointAccessor = builder.Accessor<uint8_t>("VEC4", Span<const uint8_t>(joints.data(), joints.size()));
            const uint32_t weightAccessor = builder.Accessor<float>("VEC4", Span<const float>(weights.data(), weights.size()));
            const String primitive = tube.Primitive(builder, 0, Format(R"(,"JOINTS_0":{},"WEIGHTS_0":{})", jointAccessor, weightAccessor));
            return builder.Build(Format(R"("materials":[{{}}],"meshes":[{{"primitives":[{}]}}],"skins":[{{"joints":[1,2]}}],)"
                                        R"("nodes":[{{"mesh":0,"skin":0}},{{"name":"low","children":[2]}},{{"name":"high","translation":[0,1,0]}}])",
                                        primitive));
        }

        Vector<uint8_t> Box() {
            GlbBuilder builder;
            const uint32_t positions = builder.Accessor<float>("VEC3", {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 1.f, 0.f, 1.f, 1.f, 1.f, 1.f, 0.f, 1.f, 1.f});
            const uint32_t indices = builder.Accessor<uint16_t>("SCALAR", {0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4, 1, 2, 6, 1, 6, 5, 2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7});
            return builder.Build(Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}},"indices":{}}}]}}],"nodes":[{{"mesh":0}}])", positions, indices));
        }

        std::expected<ModelLodFile, String> Make(const Vector<uint8_t>& file, const ModelLodSettings& settings = {}) {
            return MakeModelLods({file.data(), file.size()}, settings);
        }

        ModelData Import(const Vector<uint8_t>& file) {
            return Require(ImportGlb({file.data(), file.size()}));
        }

        void ExpectRefused(const Vector<uint8_t>& file, const ModelLodSettings& settings, StringView why) {
            const std::expected<ModelLodFile, String> made = Make(file, settings);
            ASSERT_FALSE(made.has_value()) << String(why).c_str();
            EXPECT_TRUE(Contains(made.error(), why)) << made.error().c_str();
        }

        /// The file of @p file with @p from in its JSON text replaced by @p to
        Vector<uint8_t> Edited(const Vector<uint8_t>& file, StringView from, StringView to) {
            GlbChunks chunks = Require(SplitGlb({file.data(), file.size()}));
            String json(chunks.json);
            const size_t at = json.find(String(from));
            EXPECT_NE(at, String::npos) << String(from).c_str();
            if (at != String::npos) {
                json.replace(at, from.size(), String(to));
            }
            chunks.json = json;
            return JoinGlb(chunks);
        }

        /// The two files say the same JSON and hold the same binary chunk
        void ExpectSameDocument(const Vector<uint8_t>& expected, const Vector<uint8_t>& actual) {
            const GlbChunks first = Require(SplitGlb({expected.data(), expected.size()}));
            const GlbChunks second = Require(SplitGlb({actual.data(), actual.size()}));
            JsonTape firstTape;
            JsonTape secondTape;
            ASSERT_TRUE(firstTape.Parse(first.json).has_value());
            ASSERT_TRUE(secondTape.Parse(second.json).has_value());
            EXPECT_TRUE(JsonEquals(JsonView(firstTape, 0), JsonView(secondTape, 0))) << String(second.json).c_str();
            ASSERT_EQ(first.binary.size(), second.binary.size());
            EXPECT_EQ(std::memcmp(first.binary.data(), second.binary.data(), first.binary.size()), 0);
        }

        void ExpectSamePrimitive(const ModelPrimitive& expected, const ModelPrimitive& actual) {
            EXPECT_EQ(expected.material, actual.material);
            ASSERT_EQ(expected.mesh.vertices.size(), actual.mesh.vertices.size());
            EXPECT_EQ(std::memcmp(expected.mesh.vertices.data(), actual.mesh.vertices.data(), expected.mesh.vertices.size() * sizeof(Vertex3D)), 0);
            EXPECT_EQ(expected.mesh.indices, actual.mesh.indices);
        }

        /// The meshes of the nodes that draw, level 0 alone
        size_t DrawnNodes(const ModelData& model) {
            size_t drawn = 0;
            for (const ModelNode& node : model.nodes) {
                drawn += node.mesh && !node.isLowerLevel ? 1 : 0;
            }
            return drawn;
        }

    }  // namespace

    TEST(GltfLodWriterTest, ATreeGetsThreeLevelsAndTheRestOfTheFileStays) {
        const Vector<uint8_t> source = MakeTreeGlb();
        const ModelData before = Import(source);

        const ModelLodFile made = Require(Make(source));

        ASSERT_EQ(made.levels.size(), 3u);
        constexpr size_t kTriangles = kTrunkTriangles + kCrownTriangles;
        EXPECT_EQ(made.levels[0].triangles, kTriangles);
        EXPECT_NEAR(static_cast<double>(made.levels[1].triangles), 0.4 * kTriangles, 0.05 * kTriangles);
        EXPECT_NEAR(static_cast<double>(made.levels[2].triangles), 0.16 * kTriangles, 0.05 * kTriangles);
        EXPECT_FLOAT_EQ(made.levels[0].screenSize, 0.25f);
        EXPECT_FLOAT_EQ(made.levels[1].screenSize, 0.125f);
        EXPECT_FLOAT_EQ(made.levels[2].screenSize, 0.0f);
        EXPECT_TRUE(made.warnings.empty());

        const ModelData after = Import(made.bytes);
        EXPECT_EQ(after.warnings, before.warnings);
        ASSERT_EQ(after.materials.size(), before.materials.size());
        ASSERT_EQ(after.meshes.size(), 3u);
        ASSERT_EQ(after.lods.size(), 1u);
        for (size_t mesh = 0; mesh < after.meshes.size(); ++mesh) {
            ASSERT_EQ(after.meshes[mesh].primitives.size(), 2u);
            for (size_t i = 0; i < 2; ++i) {
                EXPECT_EQ(after.meshes[mesh].primitives[i].material, before.meshes[0].primitives[i].material);
            }
        }
        for (size_t i = 0; i < 2; ++i) {
            ExpectSamePrimitive(before.meshes[0].primitives[i], after.meshes[0].primitives[i]);
            // A level holds only the vertices it draws
            EXPECT_LT(after.meshes[2].primitives[i].mesh.vertices.size(), before.meshes[0].primitives[i].mesh.vertices.size());
        }
        for (const uint32_t level : after.lods[0].levels) {
            EXPECT_FLOAT_EQ(after.nodes[level].rest.translation.x, 1.0f);
        }

        JsonTape tape;
        const auto chunks = SplitGlb({made.bytes.data(), made.bytes.size()});
        ASSERT_TRUE(chunks.has_value());
        ASSERT_TRUE(tape.Parse(chunks->json).has_value());
        const JsonView document(tape, 0);
        const JsonView node = *document.Find("nodes")->Items().begin();
        EXPECT_TRUE(node.Find("extensions")->Find("EXT_other").has_value());
        EXPECT_TRUE(node.Find("extras")->Find("model")->TextEquals("oak"));
        EXPECT_FALSE(document.Find("extensionsRequired").has_value());
        EXPECT_EQ(document.Find("extensionsUsed")->Size(), 2u);
    }

    TEST(GltfLodWriterTest, EveryLevelOfASkinnedModelKeepsTheSkinAndTheWeights) {
        const ModelLodFile made = Require(Make(SkinnedTube()));

        const ModelData after = Import(made.bytes);
        ASSERT_EQ(after.lods.size(), 1u);
        ASSERT_EQ(after.lods[0].levels.size(), 2u);
        for (const uint32_t level : after.lods[0].levels) {
            ASSERT_EQ(after.nodes[level].skin, Optional<uint32_t>{0});
            const ModelPrimitive& primitive = after.meshes[*after.nodes[level].mesh].primitives.front();
            ASSERT_EQ(primitive.influences.size(), primitive.mesh.vertices.size());
            for (size_t i = 0; i < primitive.influences.size(); ++i) {
                EXPECT_EQ(primitive.influences[i].joints[0], primitive.mesh.vertices[i].position.y > 1.0f ? 1 : 0);
                EXPECT_FLOAT_EQ(primitive.influences[i].weights[0], 1.0f);
            }
        }
        ExpectSameDocument(SkinnedTube(), Require(Make(made.bytes, {.levels = 1})).bytes);
    }

    TEST(GltfLodWriterTest, AListThatIsGivenSetsTheNumberOfLevels) {
        const ModelLodFile fromRatios = Require(Make(MakeTreeGlb(), {.ratios = {0.5f}}));
        ASSERT_EQ(fromRatios.levels.size(), 2u);
        EXPECT_FLOAT_EQ(fromRatios.levels[0].screenSize, 0.25f);
        EXPECT_FLOAT_EQ(fromRatios.levels[1].screenSize, 0.0f);

        const ModelLodFile fromSizes = Require(Make(MakeTreeGlb(), {.screenSizes = {0.5f, 0.2f, 0.1f, 0.05f}}));
        ASSERT_EQ(fromSizes.levels.size(), 4u);
        EXPECT_FLOAT_EQ(fromSizes.levels[3].screenSize, 0.05f);
    }

    TEST(GltfLodWriterTest, SettingsOutOfRangeOrThatDisagreeAreRefused) {
        const Vector<uint8_t> tree = MakeTreeGlb();
        ExpectRefused(tree, {.levels = 0}, "1 to 6");
        ExpectRefused(tree, {.levels = kMaxModelLodLevels + 1}, "1 to 6");
        ExpectRefused(tree, {.levels = 3, .ratios = {0.4f}}, "1 ratios for 3 levels");
        ExpectRefused(tree, {.ratios = {0.4f}, .screenSizes = {0.3f, 0.2f, 0.1f}}, "3 screen sizes for 2 levels");
        ExpectRefused(tree, {.ratios = {1.0f}}, "ratios");
        ExpectRefused(tree, {.ratios = {0.4f, 0.4f}}, "ratios");
        ExpectRefused(tree, {.screenSizes = {0.1f, 0.2f}}, "screen sizes");
        ExpectRefused(tree, {.screenSizes = {0.1f, -0.1f}}, "screen sizes");
    }

    TEST(GltfLodWriterTest, LevelsMadeHereAreMadeAgainAndTakenOff) {
        const Vector<uint8_t> source = MakeTreeGlb();
        const Vector<uint8_t> made = Require(Make(source)).bytes;

        const Vector<uint8_t> remade = Require(Make(made, {.ratios = {0.5f}})).bytes;
        EXPECT_EQ(remade, Require(Make(source, {.ratios = {0.5f}})).bytes);

        const ModelLodFile removed = Require(Make(remade, {.levels = 1}));
        ASSERT_EQ(removed.levels.size(), 1u);
        ExpectSameDocument(source, removed.bytes);
    }

    TEST(GltfLodWriterTest, LevelsOfAnyoneElseAreNotTouched) {
        const Vector<uint8_t> made = Require(Make(MakeTreeGlb())).bytes;
        const Vector<uint8_t> byHand = Edited(made, R"("bagiLods")", R"("someLods")");
        ExpectRefused(byHand, {}, "not made here");
        ExpectRefused(byHand, {.levels = 1}, "not made here");
    }

    TEST(GltfLodWriterTest, ReplaceRemakesTheLevelsOfAnyoneElseAndTheirNodesDrawNothing) {
        const Vector<uint8_t> foreign = MakeForeignLodGlb();
        ExpectRefused(foreign, {}, "replace");

        const ModelLodFile made = Require(Make(foreign, {.replace = true}));

        ASSERT_EQ(made.levels.size(), 3u);
        EXPECT_EQ(made.levels[0].triangles, kTrunkTriangles);
        ASSERT_FALSE(made.warnings.empty());
        EXPECT_TRUE(Contains(made.warnings.front(), "2 level nodes")) << made.warnings.front().c_str();
        const ModelData after = Import(made.bytes);
        EXPECT_EQ(DrawnNodes(after), 1u);
        ASSERT_EQ(after.lods.size(), 1u);
        EXPECT_EQ(after.lods[0].levels.size(), 2u);

        // The result carries our record, so a second run has nothing left to replace
        const ModelLodFile again = Require(Make(made.bytes, {.replace = true}));
        EXPECT_EQ(again.bytes, made.bytes);
        EXPECT_TRUE(again.warnings.empty());
    }

    TEST(GltfLodWriterTest, ReplaceWithOneLevelOnlyRemovesTheLevelsOfAnyoneElse) {
        const ModelLodFile removed = Require(Make(MakeForeignLodGlb(), {.levels = 1, .replace = true}));

        ASSERT_EQ(removed.levels.size(), 1u);
        EXPECT_EQ(removed.levels[0].triangles, kTrunkTriangles);
        EXPECT_FALSE(removed.warnings.empty());
        const ModelData after = Import(removed.bytes);
        EXPECT_TRUE(after.lods.empty());
        EXPECT_EQ(DrawnNodes(after), 1u);
        const String json(Require(SplitGlb({removed.bytes.data(), removed.bytes.size()})).json);
        EXPECT_FALSE(Contains(json, "MSFT_")) << json.c_str();
    }

    TEST(GltfLodWriterTest, ReplaceTakesAFileThatChangedSinceItsLevelsWereMade) {
        const Vector<uint8_t> source = MakeTreeGlb();
        const Vector<uint8_t> made = Require(Make(source)).bytes;
        const Vector<uint8_t> changed = Edited(made, R"("scenes":[{"nodes":[0]}])", R"("scenes":[{"nodes":[0,1]}])");
        ExpectRefused(changed, {}, "replace");

        const ModelLodFile remade = Require(Make(changed, {.replace = true}));

        ASSERT_EQ(remade.levels.size(), 3u);
        EXPECT_EQ(remade.levels[0].triangles, kTrunkTriangles + kCrownTriangles);
        const ModelData after = Import(remade.bytes);
        EXPECT_EQ(DrawnNodes(after), 1u);
        const ModelLodFile removed = Require(Make(remade.bytes, {.levels = 1}));
        EXPECT_EQ(removed.levels[0].triangles, kTrunkTriangles + kCrownTriangles);

        // A record with no levels left to name
        const Vector<uint8_t> staleOnly = Edited(source, R"("asset":{"version":"2.0")", R"("asset":{"version":"2.0","extras":{"bagiLods":{}})");
        ExpectRefused(staleOnly, {}, "replace");
        const ModelLodFile cleared = Require(Make(staleOnly, {.levels = 1, .replace = true}));
        ExpectSameDocument(source, cleared.bytes);
    }

    TEST(GltfLodWriterTest, ReplaceKeepsAnAssetExtrasThatIsNoObject) {
        const Vector<uint8_t> foreign = Edited(MakeForeignLodGlb(), R"("asset":{"version":"2.0")", R"("asset":{"version":"2.0","extras":"made by X")");
        // The record has nowhere to go, so only the removal is possible
        ExpectRefused(foreign, {.replace = true}, "asset.extras is not an object");

        const ModelLodFile removed = Require(Make(foreign, {.levels = 1, .replace = true}));

        const String json(Require(SplitGlb({removed.bytes.data(), removed.bytes.size()})).json);
        EXPECT_TRUE(Contains(json, R"("extras":"made by X")")) << json.c_str();
    }

    TEST(GltfLodWriterTest, AChunkOfAnUnknownTypeIsCarriedThroughMakeAndRemove) {
        const Vector<uint8_t> tree = MakeTreeGlb();
        constexpr uint32_t kUnknownChunkType = 0x52485458;  // "XTHR"
        constexpr uint32_t kPayload = 0xC0FFEE;
        Vector<uint8_t> chunk;
        AppendGlbChunk(chunk, kUnknownChunkType, &kPayload, sizeof(kPayload), 0);
        GlbChunks chunks = Require(SplitGlb({tree.data(), tree.size()}));
        chunks.others.push_back({chunk.data(), chunk.size()});
        const Vector<uint8_t> source = JoinGlb(chunks);
        const auto carried = [&chunk](const Vector<uint8_t>& file) {
            const GlbChunks split = Require(SplitGlb({file.data(), file.size()}));
            return split.others.size() == 1 && split.others.front().size() == chunk.size() && std::memcmp(split.others.front().data(), chunk.data(), chunk.size()) == 0;
        };

        const Vector<uint8_t> made = Require(Make(source)).bytes;

        EXPECT_TRUE(carried(made));
        EXPECT_TRUE(carried(Require(Make(made, {.levels = 1})).bytes));
    }

    TEST(GltfLodWriterTest, ANodeWhoseExtrasIsNoObjectGetsTheDefaultSizesWithAWarning) {
        const Vector<uint8_t> source = Edited(MakeTreeGlb(), R"("extras":{"model":"oak"})", R"("extras":"oak")");

        const ModelLodFile made = Require(Make(source, {.screenSizes = {0.5f, 0.2f, 0.1f}}));

        ASSERT_EQ(made.warnings.size(), 1u);
        EXPECT_TRUE(Contains(made.warnings.front(), "default screen sizes")) << made.warnings.front().c_str();
        ASSERT_EQ(made.levels.size(), 3u);
        EXPECT_FLOAT_EQ(made.levels[0].screenSize, kDefaultLodScreenSize);
        EXPECT_FLOAT_EQ(made.levels[1].screenSize, kDefaultLodScreenSize * kDefaultLodScreenSizeRatio);
        EXPECT_FLOAT_EQ(made.levels[2].screenSize, 0.0f);
        const String json(Require(SplitGlb({made.bytes.data(), made.bytes.size()})).json);
        EXPECT_TRUE(Contains(json, R"("extras":"oak")")) << json.c_str();
    }

    TEST(GltfLodWriterTest, TheMaterialVariantsStayOnThePrimitivesOfEveryLevel) {
        const Vector<uint8_t> source = Edited(MakeTreeGlb(), R"("material":0})", R"("material":0,"extensions":{"KHR_materials_variants":{"mappings":[{"material":1,"variants":[0]}]}}})");

        const Vector<uint8_t> made = Require(Make(source)).bytes;

        JsonTape tape;
        const auto chunks = SplitGlb({made.data(), made.size()});
        ASSERT_TRUE(chunks.has_value());
        ASSERT_TRUE(tape.Parse(chunks->json).has_value());
        size_t meshes = 0;
        for (const JsonView mesh : JsonView(tape, 0).Find("meshes")->Items()) {
            ++meshes;
            const JsonView primitive = *mesh.Find("primitives")->Items().begin();
            const Optional<JsonView> extensions = primitive.Find("extensions");
            ASSERT_TRUE(extensions.has_value()) << meshes;
            EXPECT_TRUE(extensions->Find("KHR_materials_variants").has_value()) << meshes;
        }
        EXPECT_EQ(meshes, 3u);
    }

    TEST(GltfLodWriterTest, ReplaceDoesNotTakeAFileThatDoesNotImport) {
        // A level that lists levels itself
        ExpectRefused(MakeForeignLodGlb(R"(,"extensions":{"MSFT_lod":{"ids":[2]}})"), {.replace = true}, "itself a level");
    }

    TEST(GltfLodWriterTest, ARecordThatTheFileDoesNotBearOutIsRefused) {
        const Vector<uint8_t> made = Require(Make(MakeTreeGlb())).bytes;
        const ModelLodSettings remove{.levels = 1};
        ExpectRefused(Edited(made, R"("bagiLods":{"nodes":1,)", R"("bagiLods":{"nodes":9,)"), remove, "does not fit");
        ExpectRefused(Edited(made, R"("bagiLods":{"nodes":1,)", R"("bagiLods":{"nodes":0,)"), remove, "changed");
        ExpectRefused(Edited(made, R"("meshes":1,)", R"("meshes":0,)"), remove, "changed");
        ExpectRefused(Edited(made, R"("binaryLength":)", R"("binaryLength":1)"), remove, "does not fit");
        // Someone has put a level into the scene since
        ExpectRefused(Edited(made, R"("scenes":[{"nodes":[0]}])", R"("scenes":[{"nodes":[0,1]}])"), remove, "changed");
    }

    TEST(GltfLodWriterTest, AFileWhoseLevelsCouldNotComeOffGetsNone) {
        // No reader of the engine follows a scene, so the file is read; a new node would be what the scene names
        ExpectRefused(Edited(MakeTreeGlb(), R"("scenes":[{"nodes":[0]}])", R"("scenes":[{"nodes":[0,1]}])"), {}, "leads nowhere");
    }

    TEST(GltfLodWriterTest, AModelWithNothingToSimplifyIsRefused) {
        ExpectRefused(Box(), {}, "nothing to simplify");
    }

}  // namespace BECore::Tests
