#pragma once

// The pictures of the screen-pattern fade of InstanceSet::fade and MeshInstance::fade, and of the flat picture of a model that a set ends in. The
// tests of the backends call them, as those of
// GpuScatterCases.h: every case takes a started backend with a back buffer of GpuShadow::kSceneWidth x kSceneHeight. Which pixel of the
// pattern a backend counts from differs, so the cases judge how the pixels of a shape are shared and never which one goes where.

#include <BECore/Format/Format.h>
#include <BECore/Model/ModelImpostor.h>
#include <BECore/Renderer/Render3D/LodFade.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <Common/GpuScatterCases.h>
#include <cmath>
#include <cstdlib>

namespace BECore::Tests::GpuLodFade {

    inline constexpr float kSide = 1.5f;            // of the cube and of the skinned quad, at the origin before the camera of a Camera3D
    inline constexpr float kDistance = 5.0f;        // of the camera from there
    inline constexpr float kShareTolerance = 0.1f;  // of a share of the pixels, which the outline of the shape shifts

    /// The default camera before the origin, and a light from above and the right of it
    struct Stage {
        explicit Stage(IRenderer& backend) {
            if (IGpuDevice* device = backend.GetGpuDevice()) {
                cube = Mesh::Create(*device, MakeUnitCube(), "cube"_intern);
            }
            EXPECT_TRUE(cube);
            scene.light.direction = Vec3{-1.0f, -2.0f, -2.0f};
        }

        PixelBuffer Capture(IRenderer& backend) {
            // Loaded, so that the pixels no copy keeps stay those of the frame
            PassDesc pass;
            pass.colorLoadOp = PassLoadOp::Load;
            return CaptureFrame(backend, GpuShadow::kBackground, [&] {
                const std::expected<void, String> drawn = renderer3D.Render(backend, scene, pass);
                EXPECT_TRUE(drawn.has_value()) << drawn.error().c_str();
            });
        }

        /// The screen size whose border lies @p distance from the camera for a copy of a LodFade of radius 1
        [[nodiscard]] float SizeOfBorderAt(float distance) const {
            return 1.0f / (distance * std::tan(scene.camera.fovYRadians * 0.5f));
        }

        IntrusivePtr<Mesh> cube;
        Scene3D scene;
        Renderer3D renderer3D;
    };

    /// One copy of the cube of a Stage at the origin in a buffer of its own, as a level of a field
    struct Level {
        Level(IGpuDevice& device, Mesh& cube, const Color& tint) : mesh(&cube), material{{}, tint} {
            InstanceData data = InstanceBatches::MakeData(MeshInstance{mesh, material, Mat4::Scale(Vec3{kSide, kSide, kSide})});
            InstanceBatches::Fade(data, Vec3{}, 1.0f);
            const Vec3 half{kSide * 0.5f, kSide * 0.5f, kSide * 0.5f};
            group = InstanceGroup{Aabb{-half, half}, 0, 1};
            buffer = device.CreateBuffer({BufferUsage::Vertex, sizeof(data), "LodFadeCases"_intern}, {reinterpret_cast<const std::byte*>(&data), sizeof(data)});
            EXPECT_TRUE(buffer);
        }

        /// The set over it, which this object outlives
        [[nodiscard]] InstanceSet Set(const LodFade& fade) const {
            InstanceSet set;
            set.mesh = mesh;
            set.material = material;
            set.instances = buffer.Get();
            set.groups = {&group, 1};
            set.fade = fade;
            return set;
        }

        Mesh* mesh;
        Material material;
        InstanceGroup group;
        IntrusivePtr<IGpuBuffer> buffer;
    };

    inline bool SamePixel(const PixelBuffer& a, const PixelBuffer& b, size_t offset) {
        for (size_t channel = 0; channel < kPixelChannels; ++channel) {
            if (std::abs(static_cast<int>(a.rgba[offset + channel]) - static_cast<int>(b.rgba[offset + channel])) > kPixelTolerance) {
                return false;
            }
        }
        return true;
    }

    /// The channels of a pixel, for the message of a failed comparison
    inline String PixelText(const PixelBuffer& image, size_t offset) {
        return Format("({}, {}, {}, {})", image.rgba[offset], image.rgba[offset + 1], image.rgba[offset + 2], image.rgba[offset + 3]);
    }

    /// What the pixels of a shape show, as shares of them
    struct Shares {
        float first = 0.0f;
        float second = 0.0f;
        float nothing = 0.0f;  ///< the background
    };

    /// The shape is where @p first, which shows it whole in one tint, differs from @p background; @p second shows it whole in another. Every
    /// pixel of @p image on the shape is one of the three, and every other one the background
    inline Shares ExpectOnlyThese(const PixelBuffer& image, const PixelBuffer& first, const PixelBuffer& second, const PixelBuffer& background) {
        const size_t bytes = static_cast<size_t>(GpuShadow::kSceneWidth) * GpuShadow::kSceneHeight * kPixelChannels;
        if (image.rgba.size() != bytes || first.rgba.size() != bytes || second.rgba.size() != bytes || background.rgba.size() != bytes) {
            ADD_FAILURE() << "no pictures to judge";
            return {};
        }
        uint32_t shape = 0;
        uint32_t ofFirst = 0;
        uint32_t ofSecond = 0;
        uint32_t ofNothing = 0;
        uint32_t wrong = 0;
        for (size_t offset = 0; offset < bytes; offset += kPixelChannels) {
            if (SamePixel(first, background, offset)) {
                wrong += SamePixel(image, background, offset) ? 0 : 1;
                continue;
            }
            ++shape;
            if (SamePixel(image, first, offset)) {
                ++ofFirst;
            } else if (SamePixel(image, second, offset)) {
                ++ofSecond;
            } else if (SamePixel(image, background, offset)) {
                ++ofNothing;
            } else {
                ++wrong;
            }
        }
        EXPECT_GT(shape, 1000u) << "the shape is too small to judge a share of";
        EXPECT_EQ(wrong, 0u) << "pixels of none of the pictures";
        const float total = static_cast<float>(std::max(shape, 1u));
        return {static_cast<float>(ofFirst) / total, static_cast<float>(ofSecond) / total, static_cast<float>(ofNothing) / total};
    }

    inline void ExpectShares(const Shares& shares, float first, float second, float nothing) {
        EXPECT_NEAR(shares.first, first, kShareTolerance);
        EXPECT_NEAR(shares.second, second, kShareTolerance);
        EXPECT_NEAR(shares.nothing, nothing, kShareTolerance);
    }

    /// Two levels that name one border share the pixels of a copy in its band, and beside the band one of them has all
    inline void ExpectTwoSetsOfOneBorderToShareThePixelsOfACopy(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        Stage stage(backend);
        const Level fine(*device, *stage.cube, GpuScatter::kFirstTint);
        const Level coarse(*device, *stage.cube, GpuScatter::kSecondTint);
        const PixelBuffer background = stage.Capture(backend);
        stage.scene.instanceSets = {fine.Set(LodFade{.radius = 1.0f})};
        const PixelBuffer first = stage.Capture(backend);
        stage.scene.instanceSets = {coarse.Set(LodFade{.radius = 1.0f})};
        const PixelBuffer second = stage.Capture(backend);

        const auto capture = [&](float borderAt) {
            const float size = stage.SizeOfBorderAt(borderAt);
            stage.scene.instanceSets = {fine.Set(LodFade{.radius = 1.0f, .farScreenSize = size}), coarse.Set(LodFade{.radius = 1.0f, .nearScreenSize = size})};
            return stage.Capture(backend);
        };
        // A quarter into the band from its near end
        ExpectShares(ExpectOnlyThese(capture(kDistance / 0.95f), first, second, background), 0.75f, 0.25f, 0.0f);
        const Shares nearer = ExpectOnlyThese(capture(kDistance * 1.5f), first, second, background);
        EXPECT_EQ(nearer.first, 1.0f);
        const Shares farther = ExpectOnlyThese(capture(kDistance / 1.5f), first, second, background);
        EXPECT_EQ(farther.second, 1.0f);
    }

    /// At the end of the draw distance a copy keeps a share of its pixels, and past it none
    inline void ExpectTheDrawDistanceToThinACopyOut(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        Stage stage(backend);
        const Level level(*device, *stage.cube, GpuScatter::kFirstTint);
        const PixelBuffer background = stage.Capture(backend);
        const auto capture = [&](float drawDistance) {
            stage.scene.instanceSets = {level.Set(LodFade{.radius = 1.0f, .drawDistance = drawDistance})};
            return stage.Capture(backend);
        };
        const PixelBuffer whole = capture(kDistance * 2.0f);

        // In the middle of the share of the draw distance that fades
        ExpectShares(ExpectOnlyThese(capture(kDistance / (1.0f - 0.5f * kLodFadeEndShare)), whole, whole, background), 0.5f, 0.0f, 0.5f);
        // The group reaches nearer than this end, so the shader is what leaves the copy out
        const Shares past = ExpectOnlyThese(capture(kDistance * 0.95f), whole, whole, background);
        EXPECT_EQ(past.nothing, 1.0f);
    }

    /// A fading set casts where its copies are drawn by the camera of the picture, and not where they are past their distance from it
    inline void ExpectAFadingSetToCastWhereItsCopiesAreDrawn(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        GpuScatter::Field field(backend);
        // About 6.5 and 9.1 from the camera of the field
        const Vec3 near{-1.2f, GpuScatter::kHeight, 1.0f};
        const Vec3 far{1.5f, GpuScatter::kHeight, -1.5f};
        const GpuScatter::Copies copies(*device, *field.cube, GpuScatter::kFirstTint, {{near, far}}, true);
        InstanceSet set = copies.Set(GpuScatter::kEveryDistance);
        set.fade = LodFade{.drawDistance = 8.0f};
        field.scene.instanceSets = {set};

        const PixelBuffer image = field.Capture(backend);
        field.ExpectCopy(image, near, copies.tint);
        field.ExpectUnder(image, near, true);
        field.ExpectUnder(image, far, false);
    }

    /// Two instances with the fades 0.25 and -0.25 cover the shape that @p mesh draws once
    inline void ExpectAPairToCoverTheShapeOnce(IRenderer& backend, Stage& stage, Mesh& mesh, const Mat4& model, Span<const Mat4> joints) {
        const auto add = [&](const Color& tint, float fade) {
            stage.scene.instances.push_back(MeshInstance{&mesh, Material{{}, tint}, model, joints});
            stage.scene.instances.back().fade = fade;
        };
        const PixelBuffer background = stage.Capture(backend);
        add(GpuScatter::kFirstTint, 1.0f);
        const PixelBuffer first = stage.Capture(backend);
        stage.scene.instances.clear();
        add(GpuScatter::kSecondTint, 1.0f);
        const PixelBuffer second = stage.Capture(backend);
        stage.scene.instances.clear();
        add(GpuScatter::kFirstTint, 0.25f);
        add(GpuScatter::kSecondTint, -0.25f);

        ExpectShares(ExpectOnlyThese(stage.Capture(backend), first, second, background), 0.25f, 0.75f, 0.0f);
    }

    inline void ExpectAPairOfInstancesToCoverAStaticShapeOnce(IRenderer& backend) {
        ASSERT_NE(backend.GetGpuDevice(), nullptr);
        Stage stage(backend);
        ExpectAPairToCoverTheShapeOnce(backend, stage, *stage.cube, Mat4::Scale(Vec3{kSide, kSide, kSide}), {});
    }

    /// The skinned fade shaders are apart from those of static meshes
    inline void ExpectAPairOfInstancesToCoverASkinnedShapeOnce(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        Stage stage(backend);
        constexpr float kHalfSide = kSide * 0.5f;
        Vector<SkinnedVertex3D> vertices;
        for (const Vec2& corner : {Vec2{-1.0f, -1.0f}, Vec2{1.0f, -1.0f}, Vec2{1.0f, 1.0f}, Vec2{-1.0f, 1.0f}}) {
            SkinnedVertex3D vertex;
            vertex.position = Vec3{corner.x * kHalfSide, corner.y * kHalfSide, 0.0f};
            vertex.normal = Vec3{0.0f, 0.0f, 1.0f};
            vertex.weights = Vec4{1.0f, 0.0f, 0.0f, 0.0f};
            vertices.push_back(vertex);
        }
        const Array<uint32_t, 6> indices{0, 1, 2, 0, 2, 3};
        const IntrusivePtr<Mesh> quad = Mesh::CreateSkinned(*device, {vertices.data(), vertices.size()}, {indices.data(), indices.size()});
        ASSERT_TRUE(quad);
        const Mat4 pose = Mat4::Identity();
        ExpectAPairToCoverTheShapeOnce(backend, stage, *quad, Mat4::Identity(), {&pose, 1});
    }

    /// A frame of two colours around a square hole, in the XY plane: the left half in kFirstTint and the right one in kSecondTint
    inline ModelData MakeTwoColourFrame() {
        struct Bar {
            float left;
            float right;
            float bottom;
            float top;
        };
        constexpr float kOuter = kSide * 0.5f;
        constexpr float kHole = 0.25f;
        ModelData model;
        ModelMesh mesh;
        for (const float side : {-1.0f, 1.0f}) {
            const Color& tint = side < 0.0f ? GpuScatter::kFirstTint : GpuScatter::kSecondTint;
            ModelPrimitive primitive;
            // The column of this half and its parts of the bars above and below the hole
            for (const Bar& bar : {Bar{kHole, kOuter, -kOuter, kOuter}, Bar{0.0f, kHole, kHole, kOuter}, Bar{0.0f, kHole, -kOuter, -kHole}}) {
                const float left = side < 0.0f ? -bar.right : bar.left;
                const float right = side < 0.0f ? -bar.left : bar.right;
                const auto first = static_cast<uint32_t>(primitive.mesh.vertices.size());
                for (const Vec2& corner : {Vec2{left, bar.bottom}, Vec2{right, bar.bottom}, Vec2{right, bar.top}, Vec2{left, bar.top}}) {
                    primitive.mesh.vertices.push_back({Vec3{corner.x, corner.y, 0.0f}, Vec3{0.0f, 0.0f, 1.0f}, Vec2{}});
                }
                for (const uint32_t index : {0u, 1u, 2u, 0u, 2u, 3u}) {
                    primitive.mesh.indices.push_back(first + index);
                }
            }
            primitive.material = static_cast<uint32_t>(model.materials.size());
            model.materials.push_back(ModelMaterial{.baseColorFactor = {SrgbToLinear(tint.r), SrgbToLinear(tint.g), SrgbToLinear(tint.b), 1.0f}});
            mesh.primitives.push_back(std::move(primitive));
        }
        model.meshes.push_back(std::move(mesh));
        model.nodes.emplace_back().mesh = 0u;
        return model;
    }

    /// The pixel of @p image where the camera of a Stage sees the point @p x, @p y of the plane through the origin
    inline size_t PixelOfPlane(const Stage& stage, float x, float y) {
        const float halfHeight = kDistance * std::tan(stage.scene.camera.fovYRadians * 0.5f);
        const float halfWidth = halfHeight * static_cast<float>(GpuShadow::kSceneWidth) / static_cast<float>(GpuShadow::kSceneHeight);
        const auto column = static_cast<size_t>((x / halfWidth + 1.0f) * 0.5f * static_cast<float>(GpuShadow::kSceneWidth));
        const auto row = static_cast<size_t>((1.0f - y / halfHeight) * 0.5f * static_cast<float>(GpuShadow::kSceneHeight));
        return (row * GpuShadow::kSceneWidth + column) * kPixelChannels;
    }

    /// The card of a model, drawn as the set that ends a field, shows the colours of the model where its meshes do, and its hole
    inline void ExpectAFlatPictureToShowWhatTheMeshShows(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        Stage stage(backend);
        // The ambient light alone: the normals of a card lean from those of the mesh
        stage.scene.light.intensity = 0.0f;
        stage.scene.ambient.intensity = 1.0f;
        const ModelData model = MakeTwoColourFrame();
        const std::expected<ModelImpostor, String> baked = BakeModelImpostor(model, {});
        ASSERT_TRUE(baked) << baked.error().c_str();
        const IntrusivePtr<ITexture> picture = backend.CreateTexture(baked->picture.rgba.data(), baked->picture.width, baked->picture.height);
        const IntrusivePtr<Mesh> card = Mesh::Create(*device, baked->card, "card"_intern);
        ASSERT_TRUE(picture && card);
        const PixelBuffer background = stage.Capture(backend);

        Vector<IntrusivePtr<Mesh>> halves;
        const Array<Color, 2> tints{GpuScatter::kFirstTint, GpuScatter::kSecondTint};
        for (size_t i = 0; i < tints.size(); ++i) {
            halves.push_back(Mesh::Create(*device, model.meshes[0].primitives[i].mesh, "half"_intern));
            ASSERT_TRUE(halves.back());
            stage.scene.instances.push_back(MeshInstance{halves.back().Get(), Material{{}, tints[i]}, Mat4::Identity()});
        }
        const PixelBuffer meshes = stage.Capture(backend);
        stage.scene.instances.clear();

        const Material material{.texture = picture, .alphaCutoff = kImpostorCutoff};
        InstanceData data = InstanceBatches::MakeData(MeshInstance{card.Get(), material, Mat4::Identity()});
        InstanceBatches::Fade(data, Vec3{}, 1.0f);
        const IntrusivePtr<IGpuBuffer> buffer = device->CreateBuffer({BufferUsage::Vertex, sizeof(data), "LodFadeCases"_intern}, {reinterpret_cast<const std::byte*>(&data), sizeof(data)});
        ASSERT_TRUE(buffer);
        constexpr Vec3 kHalf{kSide * 0.5f, kSide * 0.5f, 0.0f};
        const InstanceGroup group{Aabb{-kHalf, kHalf}, 0, 1};
        InstanceSet set;
        set.mesh = card.Get();
        set.material = material;
        set.instances = buffer.Get();
        set.groups = {&group, 1};
        // Past its near border, which lies half way to the camera
        set.fade = LodFade{.radius = 1.0f, .nearScreenSize = stage.SizeOfBorderAt(kDistance * 0.5f)};
        stage.scene.instanceSets = {set};
        const PixelBuffer flat = stage.Capture(backend);

        const size_t bytes = static_cast<size_t>(GpuShadow::kSceneWidth) * GpuShadow::kSceneHeight * kPixelChannels;
        ASSERT_TRUE(background.rgba.size() == bytes && meshes.rgba.size() == bytes && flat.rgba.size() == bytes);
        // The columns and the bars of both halves
        const Array<Vec2, 6> covered{Vec2{-0.5f, 0.0f}, Vec2{0.5f, 0.0f}, Vec2{-0.12f, 0.5f}, Vec2{0.12f, 0.5f}, Vec2{-0.12f, -0.5f}, Vec2{0.12f, -0.5f}};
        for (const Vec2& point : covered) {
            SCOPED_TRACE(::testing::Message() << "the point " << point.x << ", " << point.y);
            const size_t offset = PixelOfPlane(stage, point.x, point.y);
            EXPECT_FALSE(SamePixel(meshes, background, offset));
            EXPECT_TRUE(SamePixel(flat, meshes, offset)) << "the flat picture " << PixelText(flat, offset).c_str() << ", the meshes " << PixelText(meshes, offset).c_str();
        }
        // The two halves are told apart, the hole and what is beside the frame show the background
        const size_t left = PixelOfPlane(stage, -0.5f, 0.0f);
        const size_t right = PixelOfPlane(stage, 0.5f, 0.0f);
        EXPECT_GT(flat.rgba[left], flat.rgba[right]);
        EXPECT_LT(flat.rgba[left + 2], flat.rgba[right + 2]);
        for (const Vec2& point : {Vec2{0.0f, 0.0f}, Vec2{1.0f, 0.0f}}) {
            EXPECT_TRUE(SamePixel(flat, background, PixelOfPlane(stage, point.x, point.y))) << "the point " << point.x << ", " << point.y;
        }
    }

}  // namespace BECore::Tests::GpuLodFade
