// The flat picture of a model: what BakeModelImpostor() draws of it, the card that shows it and what it refuses

#include <BECore/Math/Color.h>
#include <BECore/Model/ModelImpostor.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TestText.h>
#include <algorithm>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        /// The corners of a quad as it is seen: bottom left, bottom right, top right, top left
        using Corners = Array<Vec3, 4>;

        constexpr Vec4 kRed{1.0f, 0.0f, 0.0f, 1.0f};
        constexpr Vec4 kGreen{0.0f, 1.0f, 0.0f, 1.0f};
        constexpr Vec4 kBlue{0.0f, 0.0f, 1.0f, 1.0f};
        constexpr Vec4 kWhite{1.0f, 1.0f, 1.0f, 1.0f};
        constexpr Color kRedTexel{255, 0, 0, 255};
        constexpr Color kGreenTexel{0, 255, 0, 255};
        constexpr Color kBlueTexel{0, 0, 255, 255};
        constexpr Color kWhiteTexel{255, 255, 255, 255};

        /// The quads of the card: the one that faces +Z, the one that faces -Z, then those that face +X and -X
        constexpr size_t kFront = 0;
        constexpr size_t kBack = 1;
        constexpr size_t kSide = 2;

        /// A quad in the plane @p z, between two places along X and along Y
        Corners Facing(float left, float right, float bottom, float top, float z = 0.0f) {
            return {Vec3{left, bottom, z}, Vec3{right, bottom, z}, Vec3{right, top, z}, Vec3{left, top, z}};
        }

        /// The same in the plane @p x, seen from +X: from @p front to @p back along Z
        Corners Sideways(float front, float back, float bottom, float top, float x = 0.0f) {
            return {Vec3{x, bottom, front}, Vec3{x, bottom, back}, Vec3{x, top, back}, Vec3{x, top, front}};
        }

        /// A node of its own with one quad of the material @p material, the texture upright over it
        ModelNode& AddQuad(ModelData& model, const Corners& corners, const ModelMaterial& material) {
            const Array<Vec2, 4> uvs{Vec2{0.0f, 1.0f}, Vec2{1.0f, 1.0f}, Vec2{1.0f, 0.0f}, Vec2{0.0f, 0.0f}};
            ModelPrimitive primitive;
            for (size_t i = 0; i < corners.size(); ++i) {
                primitive.mesh.vertices.push_back({corners[i], {0.0f, 0.0f, 1.0f}, uvs[i]});
            }
            primitive.mesh.indices = {0, 1, 2, 0, 2, 3};
            primitive.material = static_cast<uint32_t>(model.materials.size());
            model.materials.push_back(material);
            ModelNode node;
            node.mesh = static_cast<uint32_t>(model.meshes.size());
            model.meshes.push_back(ModelMesh{{std::move(primitive)}, {}});
            model.nodes.push_back(std::move(node));
            return model.nodes.back();
        }

        ModelNode& AddQuad(ModelData& model, const Corners& corners, const Vec4& color) {
            return AddQuad(model, corners, ModelMaterial{.baseColorFactor = color});
        }

        ModelImpostor Bake(const ModelData& model, const Vector<PixelBuffer>& images = {}) {
            return Require(BakeModelImpostor(model, {images.data(), images.size()}));
        }

        /// The texel that quad @p quad of the card shows at @p point of the model
        Color TexelAt(const ModelImpostor& impostor, size_t quad, const Vec3& point) {
            const Vertex3D* const corners = &At(impostor.card.vertices, quad * 4);
            const Vec3 across = corners[1].position - corners[0].position;
            const Vec3 up = corners[3].position - corners[0].position;
            const float right = Dot(point - corners[0].position, across) / Dot(across, across);
            const float top = Dot(point - corners[0].position, up) / Dot(up, up);
            const float u = corners[0].uv.x + (corners[1].uv.x - corners[0].uv.x) * right;
            const float v = corners[0].uv.y + (corners[3].uv.y - corners[0].uv.y) * top;
            const PixelBuffer& picture = impostor.picture;
            const size_t column = static_cast<size_t>(u * static_cast<float>(picture.width));
            const size_t row = static_cast<size_t>(v * static_cast<float>(picture.height));
            const size_t first = (row * picture.width + column) * 4;
            return {At(picture.rgba, first), At(picture.rgba, first + 1), At(picture.rgba, first + 2), At(picture.rgba, first + 3)};
        }

        Aabb BoundsOf(const MeshData& mesh) {
            Aabb box{At(mesh.vertices, 0).position, At(mesh.vertices, 0).position};
            for (const Vertex3D& vertex : mesh.vertices) {
                box.Extend(vertex.position);
            }
            return box;
        }

        void ExpectRefused(const ModelData& model, StringView why, const Vector<PixelBuffer>& images = {}) {
            const std::expected<ModelImpostor, String> baked = BakeModelImpostor(model, {images.data(), images.size()});
            ASSERT_FALSE(baked.has_value()) << String(why).c_str();
            EXPECT_TRUE(Contains(baked.error(), why)) << baked.error().c_str();
        }

    }  // namespace

    TEST(ModelImpostorTest, EachViewShowsEachColourWhereItStands) {
        ModelData model;
        AddQuad(model, Facing(-1.0f, 0.0f, 0.0f, 2.0f), kRed);
        AddQuad(model, Facing(0.0f, 1.0f, 0.0f, 2.0f), kGreen);
        AddQuad(model, Sideways(1.0f, 0.0f, 0.0f, 2.0f), kBlue);
        AddQuad(model, Sideways(0.0f, -1.0f, 0.0f, 2.0f), kWhite);

        const ModelImpostor impostor = Bake(model);

        // Both sides of a plane show one picture at one place of the model
        for (const size_t quad : {kFront, kBack}) {
            EXPECT_PRED2(ColorsEqual, TexelAt(impostor, quad, {-0.5f, 1.0f, 0.0f}), kRedTexel) << quad;
            EXPECT_PRED2(ColorsEqual, TexelAt(impostor, quad, {0.5f, 1.0f, 0.0f}), kGreenTexel) << quad;
        }
        for (const size_t quad : {kSide, kSide + 1}) {
            EXPECT_PRED2(ColorsEqual, TexelAt(impostor, quad, {0.0f, 1.0f, 0.5f}), kBlueTexel) << quad;
            EXPECT_PRED2(ColorsEqual, TexelAt(impostor, quad, {0.0f, 1.0f, -0.5f}), kWhiteTexel) << quad;
        }
    }

    TEST(ModelImpostorTest, ACutoutHoleStaysAHoleAndCarriesTheColourBesideIt) {
        ModelData model;
        ModelMaterial leaf{.baseColorFactor = kRed, .baseColorImage = 0u, .alphaMode = ModelAlphaMode::Mask};
        AddQuad(model, Facing(-1.0f, 1.0f, 0.0f, 2.0f), leaf);
        // The top left quarter is see-through
        const Vector<PixelBuffer> images{PixelBuffer{2, 2, {255, 255, 255, 0, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255}}};

        const ModelImpostor impostor = Bake(model, images);

        EXPECT_EQ(TexelAt(impostor, kFront, {-0.5f, 1.5f, 0.0f}).a, 0);
        EXPECT_PRED2(ColorsEqual, TexelAt(impostor, kFront, {0.5f, 1.5f, 0.0f}), kRedTexel);
        EXPECT_PRED2(ColorsEqual, TexelAt(impostor, kFront, {-0.5f, 0.5f, 0.0f}), kRedTexel);
        // The texel of the hole next to the leaf: no dark fringe for a filter to take
        const Color beside = TexelAt(impostor, kFront, {-0.003f, 1.5f, 0.0f});
        EXPECT_PRED2(ColorsEqual, beside, Color(255, 0, 0, 0));
    }

    TEST(ModelImpostorTest, TheNearerSurfaceOfEachViewHidesTheOneBehind) {
        ModelData model;
        AddQuad(model, Facing(-1.0f, 1.0f, 0.0f, 2.0f, -0.5f), kGreen);
        AddQuad(model, Facing(-1.0f, 1.0f, 0.0f, 2.0f, 0.5f), kRed);
        AddQuad(model, Sideways(1.0f, -1.0f, 0.0f, 2.0f, 0.5f), kBlue);
        AddQuad(model, Sideways(1.0f, -1.0f, 0.0f, 2.0f, -0.5f), kWhite);

        const ModelImpostor impostor = Bake(model);

        EXPECT_PRED2(ColorsEqual, TexelAt(impostor, kFront, {-0.7f, 1.0f, 0.0f}), kRedTexel);
        EXPECT_PRED2(ColorsEqual, TexelAt(impostor, kSide, {0.0f, 1.0f, -0.7f}), kBlueTexel);
    }

    TEST(ModelImpostorTest, TheColourIsTheTextureTimesTheFactorAndTheAlphaModeSaysWhatIsThere) {
        ModelData model;
        constexpr float kGap = 0.5f;
        uint32_t count = 0;
        const auto add = [&](const ModelMaterial& material) {
            const float left = static_cast<float>(count++) * (1.0f + kGap);
            AddQuad(model, Facing(left, left + 1.0f, 0.0f, 1.0f), material);
            return Vec3{left + 0.5f, 0.5f, 0.0f};
        };
        const Vec3 opaque = add({.baseColorFactor = {0.5f, 0.5f, 0.5f, 0.0f}});
        const Vec3 cutAway = add({.baseColorFactor = {1.0f, 1.0f, 1.0f, 0.4f}, .alphaMode = ModelAlphaMode::Mask});
        const Vec3 kept = add({.baseColorFactor = {1.0f, 1.0f, 1.0f, 0.3f}, .alphaMode = ModelAlphaMode::Mask, .alphaCutoff = 0.2f});
        const Vec3 faint = add({.baseColorFactor = {1.0f, 1.0f, 1.0f, 0.4f}, .alphaMode = ModelAlphaMode::Blend});
        const Vec3 dense = add({.baseColorFactor = {1.0f, 1.0f, 1.0f, 0.6f}, .alphaMode = ModelAlphaMode::Blend});
        const Vec3 textured = add({.baseColorFactor = {0.5f, 1.0f, 1.0f, 1.0f}, .baseColorImage = 0u});
        // An image the caller has none of is white
        const Vec3 missing = add({.baseColorImage = 1u});
        const Vector<PixelBuffer> images{PixelBuffer{1, 1, {188, 188, 188, 255}}};

        const ModelImpostor impostor = Bake(model, images);

        const uint8_t half = LinearToSrgb(0.5f);
        EXPECT_PRED2(ColorsEqual, TexelAt(impostor, kFront, opaque), Color(half, half, half, 255));
        EXPECT_EQ(TexelAt(impostor, kFront, cutAway).a, 0);
        EXPECT_PRED2(ColorsEqual, TexelAt(impostor, kFront, kept), kWhiteTexel);
        EXPECT_EQ(TexelAt(impostor, kFront, faint).a, 0);
        EXPECT_PRED2(ColorsEqual, TexelAt(impostor, kFront, dense), kWhiteTexel);
        EXPECT_PRED2(ColorsEqual, TexelAt(impostor, kFront, textured), Color(LinearToSrgb(0.5f * SrgbToLinear(188)), 188, 188, 255));
        EXPECT_PRED2(ColorsEqual, TexelAt(impostor, kFront, missing), kWhiteTexel);
    }

    TEST(ModelImpostorTest, ACoordinatePastOneShowsTheTexelTheWrapOfTheTextureGives) {
        ModelData model;
        ModelMaterial material{.baseColorImage = 0u};
        const auto add = [&](float left, TextureWrap wrap) {
            material.wraps.baseColor = {wrap, TextureWrap::Clamp};
            ModelNode& node = AddQuad(model, Facing(left, left + 1.0f, 0.0f, 1.0f), material);
            for (Vertex3D& vertex : model.meshes[*node.mesh].primitives.front().mesh.vertices) {
                vertex.uv.x *= 2.0f;
            }
            // Where u is 1.25
            return Vec3{left + 0.625f, 0.5f, 0.0f};
        };
        const Vec3 repeated = add(0.0f, TextureWrap::Repeat);
        const Vec3 mirrored = add(1.5f, TextureWrap::Mirror);
        const Vec3 clamped = add(3.0f, TextureWrap::Clamp);
        const Vector<PixelBuffer> images{PixelBuffer{2, 1, {255, 0, 0, 255, 0, 0, 255, 255}}};

        const ModelImpostor impostor = Bake(model, images);

        EXPECT_PRED2(ColorsEqual, TexelAt(impostor, kFront, repeated), Color(255, 0, 0, 255));
        EXPECT_PRED2(ColorsEqual, TexelAt(impostor, kFront, mirrored), kBlueTexel);
        EXPECT_PRED2(ColorsEqual, TexelAt(impostor, kFront, clamped), kBlueTexel);
    }

    TEST(ModelImpostorTest, TheCardSpansTheBoxOfTheModelAndFacesOutOfItsPlanes) {
        ModelData model;
        AddQuad(model, Facing(-1.0f, 1.0f, 0.0f, 4.0f), kRed).rest.translation = {1.0f, 2.0f, 3.0f};
        AddQuad(model, Sideways(0.5f, -0.5f, 0.0f, 4.0f), kGreen).rest.translation = {1.0f, 2.0f, 3.0f};

        const ModelImpostor impostor = Bake(model);

        const Aabb box = BoundsOf(impostor.card);
        EXPECT_EQ(box.min, (Vec3{0.0f, 2.0f, 2.5f}));
        EXPECT_EQ(box.max, (Vec3{2.0f, 6.0f, 3.5f}));
        ASSERT_EQ(impostor.card.vertices.size(), 16u);
        ASSERT_EQ(impostor.card.indices.size(), 24u);
        const Array<Vec3, 4> faces{Vec3{0.0f, 0.0f, 1.0f}, Vec3{0.0f, 0.0f, -1.0f}, Vec3{1.0f, 0.0f, 0.0f}, Vec3{-1.0f, 0.0f, 0.0f}};
        for (size_t first = 0; first < impostor.card.indices.size(); first += 3) {
            const Vertex3D& a = At(impostor.card.vertices, impostor.card.indices[first]);
            const Vertex3D& b = At(impostor.card.vertices, impostor.card.indices[first + 1]);
            const Vertex3D& c = At(impostor.card.vertices, impostor.card.indices[first + 2]);
            const Vec3& face = faces[first / 6];
            EXPECT_GT(Dot(Cross(b.position - a.position, c.position - a.position), face), 0.0f) << first;
            EXPECT_GT(Dot(a.normal, face), 0.0f) << "lit from its own side";
            EXPECT_GT(a.normal.y, 0.0f) << "and from above";
            EXPECT_NEAR(a.normal.Length(), 1.0f, 1.0e-5f);
        }
        // The views are as high as the picture allows and keep the box's shape
        EXPECT_EQ(impostor.picture.height, kImpostorViewSide);
        EXPECT_LE(impostor.picture.width, 2 * kImpostorViewSide);
        const auto texelsOf = [&impostor](size_t quad) {
            const Vertex3D* const corners = &At(impostor.card.vertices, quad * 4);
            return Vec2{(corners[1].uv.x - corners[0].uv.x) * static_cast<float>(impostor.picture.width), (corners[0].uv.y - corners[3].uv.y) * static_cast<float>(impostor.picture.height)};
        };
        EXPECT_NEAR(texelsOf(kFront).x / texelsOf(kFront).y, 2.0f / 4.0f, 1.0e-4f);
        EXPECT_NEAR(texelsOf(kSide).x / texelsOf(kSide).y, 1.0f / 4.0f, 1.0e-4f);
    }

    TEST(ModelImpostorTest, SkinnedPrimitivesAndLowerLevelsAreNotInThePicture) {
        ModelData model;
        AddQuad(model, Facing(0.0f, 1.0f, 0.0f, 1.0f), kRed);
        AddQuad(model, Facing(5.0f, 6.0f, 0.0f, 1.0f), kGreen).isLowerLevel = true;
        ModelNode& skinned = AddQuad(model, Facing(-6.0f, -5.0f, 0.0f, 1.0f), kBlue);
        skinned.skin = 0u;
        model.meshes.back().primitives[0].influences.resize(4);
        model.skins.resize(1);

        const ModelImpostor impostor = Bake(model);

        const Aabb box = BoundsOf(impostor.card);
        EXPECT_EQ(box.min.x, 0.0f);
        EXPECT_EQ(box.max.x, 1.0f);
    }

    TEST(ModelImpostorTest, TheSameModelGivesTheSameBytes) {
        ModelData model;
        AddQuad(model, {Vec3{-1.0f, 0.0f, 0.3f}, Vec3{0.7f, 0.1f, -0.2f}, Vec3{0.9f, 1.7f, 0.0f}, Vec3{-0.6f, 2.0f, 0.5f}}, kRed);
        AddQuad(model, Sideways(1.0f, -1.0f, 0.3f, 1.1f, 0.2f), kGreen);

        const ModelImpostor first = Bake(model);
        const ModelImpostor second = Bake(model);

        EXPECT_EQ(first.picture.width, second.picture.width);
        EXPECT_EQ(first.picture.rgba, second.picture.rgba);
        // Edges that cross texels leave partial alpha
        EXPECT_TRUE(std::any_of(first.picture.rgba.begin(), first.picture.rgba.end(), [](uint8_t value) { return value == 128; }));
    }

    TEST(ModelImpostorTest, WhatCannotBeShownIsAReason) {
        ExpectRefused({}, "nothing");

        ModelData flat;
        AddQuad(flat, {Vec3{0.0f, 0.0f, 0.0f}, Vec3{1.0f, 0.0f, 0.0f}, Vec3{1.0f, 0.0f, -1.0f}, Vec3{0.0f, 0.0f, -1.0f}}, kRed);
        ExpectRefused(flat, "height or no width");

        ModelData broken;
        AddQuad(broken, Facing(0.0f, 1.0f, 0.0f, std::numeric_limits<float>::quiet_NaN()), kRed);
        ExpectRefused(broken, "not a number");

        ModelData unseen;
        AddQuad(unseen, Facing(0.0f, 1.0f, 0.0f, 1.0f), ModelMaterial{.baseColorImage = 0u, .alphaMode = ModelAlphaMode::Mask});
        ExpectRefused(unseen, "nothing", {PixelBuffer{1, 1, {255, 255, 255, 0}}});
    }

    TEST(ModelImpostorTest, AModelOfHugeTrianglesOverOneAnotherIsRefusedForItsWork) {
        ModelData model;
        AddQuad(model, Facing(0.0f, 1.0f, 0.0f, 1.0f), kRed);
        MeshData& mesh = model.meshes[0].primitives[0].mesh;
        // Each covers the whole view, which is some 2^18 sample tests
        const size_t triangles = static_cast<size_t>(kMaxImpostorSampleTests >> 18u) + 64;
        mesh.indices.clear();
        for (size_t i = 0; i < triangles; ++i) {
            mesh.indices.insert(mesh.indices.end(), {0u, 1u, 2u});
        }

        ExpectRefused(model, "work");
    }

}  // namespace BECore::Tests
