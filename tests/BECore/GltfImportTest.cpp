#include <BECore/Model/GltfCollision.h>
#include <BECore/Model/GltfImport.h>
#include <Common/GlbBuilder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TestText.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint8_t kPngBytes[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n', 1, 2, 3};
        constexpr uint8_t kJpegBytes[] = {0xFF, 0xD8, 0xFF, 0xE0, 4};

        /// Four corners of a unit square in XY, counter-clockwise from the origin
        uint32_t SquarePositions(GlbBuilder& builder) {
            return builder.Accessor<float>("VEC3", {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f});
        }

        uint32_t SquareIndices(GlbBuilder& builder) {
            return builder.Accessor<uint16_t>("SCALAR", {0, 1, 2, 0, 2, 3});
        }

        std::expected<ModelData, String> Import(const Vector<uint8_t>& file) {
            return ImportGlb({file.data(), file.size()});
        }

        /// The file of one mesh of one primitive given as JSON
        std::expected<ModelData, String> ImportPrimitive(const GlbBuilder& builder, StringView primitive, StringView members = {}) {
            String json = Format(R"("meshes":[{{"primitives":[{}]}}])", primitive);
            if (!members.empty()) {
                json += ",";
                json.append(members.data(), members.size());
            }
            return Import(builder.Build(json));
        }

        void ExpectRefused(const std::expected<ModelData, String>& model, StringView why) {
            ASSERT_FALSE(model.has_value()) << String(why).c_str();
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

    }  // namespace

    TEST(GltfImportTest, ASkinnedPrimitiveWithItsMaterial) {
        GlbBuilder builder;
        const uint32_t positions = SquarePositions(builder);
        const uint32_t normals = builder.Accessor<float>("VEC3", {0.0f, 0.0f, 2.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f});
        const uint32_t uvs = builder.Accessor<uint8_t>("VEC2", {0, 255, 255, 255, 255, 0, 0, 0}, true);
        const uint32_t joints = builder.Accessor<uint8_t>("VEC4", {0, 1, 0, 0, 1, 0, 0, 0, 2, 3, 0, 0, 1, 0, 0, 0});
        const uint32_t weights = builder.Accessor<float>("VEC4", {0.5f, 0.5f, 0, 0, 1, 0, 0, 0, 0.25f, 0.75f, 0, 0, 1, 0, 0, 0});
        const uint32_t indices = SquareIndices(builder);
        const uint32_t png = builder.View(kPngBytes, sizeof(kPngBytes));
        const uint32_t jpeg = builder.View(kJpegBytes, sizeof(kJpegBytes));

        const String members = Format(R"("images":[{{"bufferView":{},"mimeType":"image/jpeg"}},{{"bufferView":{},"mimeType":"image/png"}}],"textures":[{{"source":1}},{{"source":0}}],)"
                                      R"("materials":[{{}},{{"pbrMetallicRoughness":{{"baseColorFactor":[0.25,0.5,1,0.5],"baseColorTexture":{{"index":0}},"metallicFactor":0.25,"roughnessFactor":2}},)"
                                      R"("normalTexture":{{"index":1,"scale":0.5}},"alphaMode":"MASK","alphaCutoff":0.75,"doubleSided":true,"emissiveFactor":[1,0.5,0]}}])",
                                      jpeg, png);
        const ModelData model = Require(ImportPrimitive(
            builder,
            Format(R"({{"attributes":{{"POSITION":{},"NORMAL":{},"TEXCOORD_0":{},"JOINTS_0":{},"WEIGHTS_0":{}}},"indices":{},"material":1}})", positions, normals, uvs, joints, weights, indices),
            members));

        ASSERT_EQ(model.meshes.size(), 1u);
        ASSERT_EQ(model.meshes[0].primitives.size(), 1u);
        const ModelPrimitive& primitive = model.meshes[0].primitives[0];
        ASSERT_EQ(primitive.mesh.vertices.size(), 4u);
        EXPECT_EQ(primitive.mesh.indices, (Vector<uint32_t>{0, 1, 2, 0, 2, 3}));
        EXPECT_EQ(primitive.mesh.vertices[2].position, Vec3(1.0f, 1.0f, 0.0f));
        EXPECT_EQ(primitive.mesh.vertices[0].normal, Vec3(0.0f, 0.0f, 1.0f)) << "normals are made unit";
        EXPECT_EQ(primitive.mesh.vertices[0].uv, Vec2(0.0f, 1.0f));
        ASSERT_EQ(primitive.influences.size(), 4u);
        EXPECT_EQ(primitive.influences[2].joints[1], 3);
        EXPECT_EQ(primitive.influences[2].weights[1], 0.75f);
        EXPECT_EQ(model.meshes[0].bounds.min, Vec3(0.0f, 0.0f, 0.0f));
        EXPECT_EQ(model.meshes[0].bounds.max, Vec3(1.0f, 1.0f, 0.0f));

        ASSERT_EQ(primitive.material, Optional<uint32_t>(1));
        ASSERT_EQ(model.materials.size(), 2u);
        EXPECT_FALSE(model.materials[0].baseColorImage.has_value());
        // What a material leaves out is what glTF says it is
        EXPECT_EQ(model.materials[0].metallicFactor, 1.0f);
        EXPECT_EQ(model.materials[0].roughnessFactor, 1.0f);
        EXPECT_EQ(model.materials[0].emissiveFactor, Vec3(0.0f, 0.0f, 0.0f));
        const ModelMaterial& material = model.materials[1];
        EXPECT_EQ(material.metallicFactor, 0.25f);
        EXPECT_EQ(material.roughnessFactor, 1.0f) << "kept in the range of glTF";
        EXPECT_EQ(material.emissiveFactor, Vec3(1.0f, 0.5f, 0.0f));
        EXPECT_EQ(material.baseColorFactor, Vec4(0.25f, 0.5f, 1.0f, 0.5f));
        EXPECT_EQ(material.alphaMode, ModelAlphaMode::Mask);
        EXPECT_EQ(material.alphaCutoff, 0.75f);
        EXPECT_EQ(material.normalScale, 0.5f);
        EXPECT_TRUE(material.doubleSided);
        const ModelImage& baseColor = At(model.images, Require(material.baseColorImage));
        EXPECT_EQ(baseColor.format, ModelImageFormat::Png);
        EXPECT_EQ(baseColor.bytes, Vector<uint8_t>(kPngBytes, kPngBytes + sizeof(kPngBytes)));
        EXPECT_EQ(At(model.images, Require(material.normalImage)).format, ModelImageFormat::Jpeg);
        EXPECT_TRUE(model.warnings.empty()) << model.warnings.front().c_str();
    }

    TEST(GltfImportTest, WithoutNormalsEveryTriangleGetsItsOwnFlatOnes) {
        GlbBuilder builder;
        // Two triangles that share an edge and lie in different planes
        const uint32_t positions = builder.Accessor<float>("VEC3", {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f});
        const uint32_t joints = builder.Accessor<uint16_t>("VEC4", {0, 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0, 3, 0, 0, 0});
        const uint32_t weights = builder.Accessor<float>("VEC4", {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0});
        const uint32_t indices = builder.Accessor<uint8_t>("SCALAR", {0, 1, 2, 0, 3, 1});

        const ModelData model = Require(ImportPrimitive(builder, Format(R"({{"attributes":{{"POSITION":{},"JOINTS_0":{},"WEIGHTS_0":{}}},"indices":{}}})", positions, joints, weights, indices)));

        const ModelPrimitive& primitive = At(At(model.meshes, 0).primitives, 0);
        ASSERT_EQ(primitive.mesh.vertices.size(), 6u);
        EXPECT_EQ(primitive.mesh.indices, (Vector<uint32_t>{0, 1, 2, 3, 4, 5}));
        EXPECT_EQ(primitive.mesh.vertices[0].normal, Vec3(0.0f, 0.0f, 1.0f));
        EXPECT_EQ(primitive.mesh.vertices[3].normal, Vec3(0.0f, 1.0f, 0.0f));
        EXPECT_EQ(primitive.mesh.vertices[4].position, Vec3(0.0f, 0.0f, 1.0f));
        ASSERT_EQ(primitive.influences.size(), 6u);
        EXPECT_EQ(primitive.influences[4].joints[0], 3) << "an influence follows its vertex";
    }

    TEST(GltfImportTest, APrimitiveWithoutIndicesTakesItsVerticesInOrder) {
        GlbBuilder builder;
        const uint32_t positions = builder.Accessor<float>("VEC3", {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f});

        const ModelData model = Require(ImportPrimitive(builder, Format(R"({{"attributes":{{"POSITION":{}}}}})", positions)));

        EXPECT_EQ(At(At(model.meshes, 0).primitives, 0).mesh.indices, (Vector<uint32_t>{0, 1, 2}));
    }

    TEST(GltfImportTest, WeightsAreMadeToSumToOne) {
        GlbBuilder builder;
        const uint32_t positions = builder.Accessor<float>("VEC3", {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f});
        // A joint a byte cannot hold in a slot of no weight is not used
        const uint32_t joints = builder.Accessor<uint16_t>("VEC4", {1, 2, 600, 9, 5, 6, 7, 8, 1, 0, 0, 0});
        const uint32_t weights = builder.Accessor<float>("VEC4", {2.0f, 6.0f, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0});

        const ModelData model = Require(ImportPrimitive(builder, Format(R"({{"attributes":{{"POSITION":{},"JOINTS_0":{},"WEIGHTS_0":{}}}}})", positions, joints, weights)));

        const Vector<ModelSkinInfluence>& influences = At(At(model.meshes, 0).primitives, 0).influences;
        ASSERT_EQ(influences.size(), 3u);
        EXPECT_EQ(influences[0].weights, (Array<float, 4>{0.25f, 0.75f, 0.0f, 0.0f}));
        EXPECT_EQ(influences[0].joints, (Array<uint8_t, 4>{1, 2, 0, 0}));
        EXPECT_EQ(influences[1].weights, (Array<float, 4>{1.0f, 0.0f, 0.0f, 0.0f})) << "no weight at all: the first joint takes it";
        EXPECT_EQ(influences[1].joints, (Array<uint8_t, 4>{5, 0, 0, 0}));
    }

    TEST(GltfImportTest, WeightsAndJointsThatCannotBeUsedAreRefused) {
        const auto import = [](uint16_t joint, float weight) {
            GlbBuilder builder;
            const uint32_t positions = builder.Accessor<float>("VEC3", {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f});
            const uint32_t joints = builder.Accessor<uint16_t>("VEC4", {joint, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
            const uint32_t weights = builder.Accessor<float>("VEC4", {weight, 1, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0});
            return ImportPrimitive(builder, Format(R"({{"attributes":{{"POSITION":{},"JOINTS_0":{},"WEIGHTS_0":{}}}}})", positions, joints, weights));
        };
        ExpectRefused(import(256, 1.0f), "joint 256");
        ExpectRefused(import(0, -1.0f), "negative weight");
    }

    TEST(GltfImportTest, IndicesOutOfRangeAreRefused) {
        GlbBuilder builder;
        const uint32_t positions = SquarePositions(builder);
        const uint32_t indices = builder.Accessor<uint16_t>("SCALAR", {0, 1, 4});
        const uint32_t two = builder.Accessor<uint16_t>("SCALAR", {0, 1});
        const uint32_t short2 = builder.Accessor<float>("VEC3", {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f});
        const uint32_t signedIndices = builder.Accessor<int16_t>("SCALAR", {0, 1, 2});

        const auto withPrimitive = [&](StringView rest, StringView members = {}) { return ImportPrimitive(builder, Format(R"({{"attributes":{{"POSITION":{}}},{}}})", positions, rest), members); };
        ExpectRefused(withPrimitive(Format(R"("indices":{})", indices)), "index 4 for 4 vertices");
        ExpectRefused(withPrimitive(Format(R"("indices":{})", two)), "whole triangles");
        ExpectRefused(withPrimitive(Format(R"("indices":{})", signedIndices)), "unsigned integers");
        ExpectRefused(withPrimitive(R"("indices":99)"), "accessor 99");
        ExpectRefused(withPrimitive(R"("material":0)"), "'material' is 0, and there are 0");
        ExpectRefused(ImportPrimitive(builder, Format(R"({{"attributes":{{"POSITION":{},"NORMAL":{}}}}})", positions, short2)), "2 elements for 4 vertices");

        const auto withMaterial = [&](StringView textures, StringView images) {
            const String members = Format(R"("materials":[{{"normalTexture":{{"index":0}}}}],"textures":[{}],"images":[{}])", textures, images);
            return Import(builder.Build(members));
        };
        ExpectRefused(withMaterial("", ""), "'index' is 0, and there are 0");
        ExpectRefused(withMaterial(R"({"source":0})", ""), "'source' is 0, and there are 0");
        ExpectRefused(withMaterial(R"({"source":0})", R"({"bufferView":99})"), "bufferView 99");
        ExpectRefused(withMaterial(R"({"source":0})", "{}"), "neither");
    }

    TEST(GltfImportTest, ARequiredExtensionAndAHalfColourAreRefused) {
        ExpectRefused(Import(GlbBuilder().Build(R"("extensionsRequired":["KHR_draco_mesh_compression"])")), "KHR_draco_mesh_compression");
        ExpectRefused(Import(GlbBuilder().Build(R"("materials":[{"pbrMetallicRoughness":{"baseColorFactor":[1,1,1]}}])")), "array of 4");
        EXPECT_TRUE(Import(GlbBuilder().Build(R"("extensionsUsed":["KHR_materials_unlit"])")).has_value());
    }

    TEST(GltfImportTest, ARefusalThatRepeatsTheFileIsStillOneShortLine) {
        const auto result = Import(GlbBuilder().Build(Format(R"("extensionsRequired":["EXT\nforged line{}"])", String(1000, 'x'))));
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().find('\n'), String::npos) << result.error().c_str();
        EXPECT_LT(result.error().size(), 200u);
    }

    TEST(GltfImportTest, PrimitivesThatShareAnAccessorShareOneBudget) {
        GlbBuilder builder;
        // Each primitive fits the budget alone, the two do not
        const Vector<float> values((kMaxModelVertices / 2 + 3) * 3, 0.0f);
        const uint32_t positions = builder.Accessor<float>("VEC3", Span<const float>(values.data(), values.size()));
        const uint32_t indices = builder.Accessor<uint8_t>("SCALAR", {0, 1, 2});
        const String primitive = Format(R"({{"attributes":{{"POSITION":{},"NORMAL":{}}},"indices":{}}})", positions, positions, indices);

        ExpectRefused(ImportPrimitive(builder, Format("{},{}", primitive, primitive)), "more than");
    }

    TEST(GltfImportTest, CollisionPartsThatPlaceMoreThanTheLimitAreRefused) {
        ModelData model;
        ModelPrimitive primitive;
        primitive.mesh.vertices.resize(kMaxPlacedVertices / kMaxCollisionParts + 1);
        model.meshes.push_back(ModelMesh{{std::move(primitive)}, {}});
        ModelNode node;
        node.name = "UCX_Part"_intern;
        node.mesh = 0u;
        model.nodes.resize(kMaxCollisionParts, node);

        const auto imported = ImportGltfCollision(model);

        ASSERT_FALSE(imported.has_value());
        EXPECT_TRUE(Contains(imported.error(), "place more than")) << imported.error().c_str();
    }

    TEST(GltfImportTest, ImagesThatOverlapAreRefusedAndOnesOfOneViewAreKeptOnce) {
        GlbBuilder builder;
        const uint32_t png = builder.View(kPngBytes, sizeof(kPngBytes));
        ASSERT_EQ(png, 0u);
        const String textures = R"("textures":[{"source":0},{"source":1}],"materials":[{"normalTexture":{"index":0}},{"normalTexture":{"index":1}}])";

        const ModelData shared = Require(Import(builder.Build(Format(R"("images":[{{"bufferView":0}},{{"bufferView":0}}],{})", textures))));
        EXPECT_EQ(shared.images.size(), 1u);
        EXPECT_EQ(At(shared.materials, 1).normalImage, Optional<uint32_t>(0));

        // A second view of the same bytes, one byte shorter
        const String json = Format(R"({{"buffers":[{{"byteLength":{0}}}],"bufferViews":[{{"buffer":0,"byteLength":{0}}},{{"buffer":0,"byteLength":{1}}}],)"
                                   R"("images":[{{"bufferView":0}},{{"bufferView":1}}],{2}}})",
                                   sizeof(kPngBytes), sizeof(kPngBytes) - 1, textures);
        ExpectRefused(Import(MakeGlb(json, {kPngBytes, sizeof(kPngBytes)})), "overlap");
    }

    TEST(GltfImportTest, TheMetallicRoughnessOcclusionAndEmissiveMapsAreReadAndAnImageOfTwoOfThemIsKeptOnce) {
        GlbBuilder builder;
        const uint32_t orm = builder.View(kPngBytes, sizeof(kPngBytes));
        const uint32_t glow = builder.View(kJpegBytes, sizeof(kJpegBytes));
        const String members = Format(R"("images":[{{"bufferView":{}}},{{"bufferView":{}}}],"textures":[{{"source":0}},{{"source":1}}],)"
                                      R"("materials":[{{}},{{"pbrMetallicRoughness":{{"metallicRoughnessTexture":{{"index":0}}}},"occlusionTexture":{{"index":0,"strength":0.25}},)"
                                      R"("emissiveTexture":{{"index":1}},"emissiveFactor":[1,0.5,0],)"
                                      R"("extensions":{{"KHR_materials_emissive_strength":{{"emissiveStrength":4}}}}}}])",
                                      orm, glow);

        const ModelData model = Require(Import(builder.Build(members)));

        const ModelMaterial& plain = At(model.materials, 0);
        EXPECT_FALSE(plain.metallicRoughnessImage || plain.occlusionImage || plain.emissiveImage);
        EXPECT_EQ(plain.occlusionStrength, 1.0f);
        const ModelMaterial& material = At(model.materials, 1);
        ASSERT_TRUE(material.metallicRoughnessImage && material.occlusionImage && material.emissiveImage);
        EXPECT_EQ(model.images.size(), 2u);
        EXPECT_EQ(material.metallicRoughnessImage, material.occlusionImage);
        EXPECT_EQ(At(model.images, *material.metallicRoughnessImage).format, ModelImageFormat::Png);
        EXPECT_EQ(At(model.images, *material.emissiveImage).format, ModelImageFormat::Jpeg);
        EXPECT_EQ(material.occlusionStrength, 0.25f);
        EXPECT_EQ(material.emissiveFactor, Vec3(4.0f, 2.0f, 0.0f)) << "the factor is kept in 0 to 1 first, then the strength multiplies it";
        EXPECT_TRUE(model.warnings.empty());
    }

    TEST(GltfImportTest, TheOcclusionStrengthAndTheEmissiveStrengthAreKeptInTheirRange) {
        const auto materialOf = [](StringView material) { return Import(GlbBuilder().Build(Format(R"("materials":[{}])", material))); };

        const ModelData loud = Require(materialOf(R"({"emissiveFactor":[1,1,1],"extensions":{"KHR_materials_emissive_strength":{"emissiveStrength":1e30}}})"));
        EXPECT_EQ(At(loud.materials, 0).emissiveFactor, Vec3(kMaxEmissiveStrength, kMaxEmissiveStrength, kMaxEmissiveStrength));
        const ModelData dark = Require(materialOf(R"({"emissiveFactor":[1,1,1],"extensions":{"KHR_materials_emissive_strength":{"emissiveStrength":-3}}})"));
        EXPECT_EQ(At(dark.materials, 0).emissiveFactor, Vec3(0.0f, 0.0f, 0.0f));
        const ModelData unnamed = Require(materialOf(R"({"emissiveFactor":[2,1,1],"extensions":{"KHR_materials_emissive_strength":{}}})"));
        EXPECT_EQ(At(unnamed.materials, 0).emissiveFactor, Vec3(1.0f, 1.0f, 1.0f)) << "without a strength the factor is the file's, kept in 0 to 1";

        GlbBuilder builder;
        const uint32_t png = builder.View(kPngBytes, sizeof(kPngBytes));
        const String members = Format(R"("images":[{{"bufferView":{}}}],"textures":[{{"source":0}}],"materials":[{{"occlusionTexture":{{"index":0,"strength":7}}}}])", png);
        EXPECT_EQ(At(Require(Import(builder.Build(members))).materials, 0).occlusionStrength, 1.0f);
    }

    TEST(GltfImportTest, AMapThatIsMalformedIsRefusedAndASecondSetOfCoordinatesIsAWarning) {
        const auto build = [](StringView material) {
            GlbBuilder builder;
            const uint32_t png = builder.View(kPngBytes, sizeof(kPngBytes));
            return Import(builder.Build(Format(R"("images":[{{"bufferView":{}}}],"textures":[{{"source":0}}],"materials":[{}])", png, material)));
        };

        ExpectRefused(build(R"({"occlusionTexture":{"index":1}})"), "'index' is 1");
        ExpectRefused(build(R"({"emissiveTexture":{"index":5}})"), "'index' is 5");
        ExpectRefused(build(R"({"pbrMetallicRoughness":{"metallicRoughnessTexture":{"index":-1}}})"), "index");
        ExpectRefused(build(R"({"occlusionTexture":{"index":0,"strength":"high"}})"), "strength");
        ExpectRefused(build(R"({"occlusionTexture":0})"), "occlusionTexture");
        ExpectRefused(build(R"({"emissiveTexture":{}})"), "without an index");
        ExpectRefused(build(R"({"extensions":{"KHR_materials_emissive_strength":{"emissiveStrength":"x"}}})"), "emissiveStrength");
        ExpectRefused(build(R"({"extensions":{"KHR_materials_emissive_strength":1}})"), "KHR_materials_emissive_strength");
        ExpectRefused(build(R"({"extensions":{"KHR_materials_emissive_strength":{"emissiveStrength":1e999}}})"), "emissiveStrength");

        const ModelData model = Require(build(R"({"emissiveTexture":{"index":0,"texCoord":1},"occlusionTexture":{"index":0,"texCoord":0}})"));
        EXPECT_TRUE(HasWarning(model, "only the first texture coordinates"));
        EXPECT_TRUE(At(model.materials, 0).emissiveImage.has_value());
    }

    TEST(GltfImportTest, ATextureIsReadWithTheWrapsOfItsSamplerAndRepeatsWithoutOne) {
        GlbBuilder builder;
        const uint32_t png = builder.View(kPngBytes, sizeof(kPngBytes));
        const String members = Format(R"("images":[{{"bufferView":{}}}],"samplers":[{{"wrapS":33071,"wrapT":33648}},{{"wrapT":33071}}],)"
                                      R"("textures":[{{"source":0,"sampler":0}},{{"source":0,"sampler":1}},{{"source":0}}],)"
                                      R"("materials":[{{"pbrMetallicRoughness":{{"baseColorTexture":{{"index":0}},"metallicRoughnessTexture":{{"index":1}}}},)"
                                      R"("normalTexture":{{"index":2}}}}])",
                                      png);

        const ModelData model = Require(Import(builder.Build(members)));

        EXPECT_EQ(model.images.size(), 1u) << "two samplers of one image keep it once";
        const SurfaceWraps& wraps = At(model.materials, 0).wraps;
        EXPECT_TRUE((wraps.baseColor == TextureWrapping{TextureWrap::Clamp, TextureWrap::Mirror}));
        EXPECT_TRUE((wraps.metallicRoughness == TextureWrapping{TextureWrap::Repeat, TextureWrap::Clamp}));
        EXPECT_TRUE((wraps.normal == TextureWrapping{TextureWrap::Repeat, TextureWrap::Repeat}));
    }

    TEST(GltfImportTest, ASamplerThatIsMalformedIsRefused) {
        const auto build = [](StringView texture, StringView samplers) {
            GlbBuilder builder;
            const uint32_t png = builder.View(kPngBytes, sizeof(kPngBytes));
            return Import(builder.Build(Format(R"("images":[{{"bufferView":{}}}],"textures":[{}],"samplers":{},"materials":[{{"emissiveTexture":{{"index":0}}}}])", png, texture, samplers)));
        };

        ExpectRefused(build(R"({"source":0,"sampler":1})", R"([{}])"), "'sampler' is 1");
        ExpectRefused(build(R"({"source":0,"sampler":"nearest"})", R"([{}])"), "sampler");
        ExpectRefused(build(R"({"source":0,"sampler":0})", R"([{"wrapS":1}])"), "wrapS is 1");
        ExpectRefused(build(R"({"source":0,"sampler":0})", R"([{"wrapT":"repeat"}])"), "wrapT");
        ExpectRefused(build(R"({"source":0})", R"({})"), "samplers");
    }

    TEST(GltfImportTest, CoordinatesPastOneAreAWarningOnlyUnderATextureThatClampsAlongThatAxis) {
        const auto warns = [](uint32_t wrapS, uint32_t wrapT) {
            GlbBuilder builder;
            const uint32_t positions = SquarePositions(builder);
            const uint32_t indices = SquareIndices(builder);
            // Past 1 along u alone
            const uint32_t uvs = builder.Accessor<float>("VEC2", {0.0f, 0.0f, 2.0f, 0.0f, 2.0f, 1.0f, 0.0f, 1.0f});
            const uint32_t png = builder.View(kPngBytes, sizeof(kPngBytes));
            const String primitive = Format(R"({{"attributes":{{"POSITION":{},"TEXCOORD_0":{}}},"indices":{},"material":0}})", positions, uvs, indices);
            const String members = Format(R"("images":[{{"bufferView":{}}}],"samplers":[{{"wrapS":{},"wrapT":{}}}],"textures":[{{"source":0,"sampler":0}}],)"
                                          R"("materials":[{{"normalTexture":{{"index":0}}}}])",
                                          png, wrapS, wrapT);
            return HasWarning(Require(ImportPrimitive(builder, primitive, members)), "outside 0 to 1");
        };

        EXPECT_TRUE(warns(33071, 10497));
        EXPECT_FALSE(warns(10497, 33071));
        EXPECT_FALSE(warns(33648, 33071));
    }

    TEST(GltfImportTest, WhatIsNotShownIsAWarningSaidOnce) {
        GlbBuilder builder;
        const uint32_t positions = SquarePositions(builder);
        const uint32_t indices = SquareIndices(builder);
        const String lines = Format(R"({{"attributes":{{"POSITION":{}}},"mode":1}})", positions);
        const String triangles = Format(R"({{"attributes":{{"POSITION":{},"JOINTS_1":0}},"indices":{},"targets":[{{}}],"material":0}})", positions, indices);
        const String members = R"("materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}],"textures":[{"source":0}],"images":[{"uri":"skin.png"}])";

        const ModelData model = Require(ImportPrimitive(builder, Format("{},{},{}", lines, lines, triangles), members));

        EXPECT_EQ(At(model.meshes, 0).primitives.size(), 1u);
        EXPECT_FALSE(At(model.materials, 0).baseColorImage.has_value());
        EXPECT_TRUE(model.images.empty());
        EXPECT_TRUE(HasWarning(model, "not a triangle list"));
        EXPECT_TRUE(HasWarning(model, "morph targets"));
        EXPECT_TRUE(HasWarning(model, "JOINTS_1"));
        EXPECT_TRUE(HasWarning(model, "uri"));
        EXPECT_EQ(model.warnings.size(), 4u);
    }

}  // namespace BECore::Tests
