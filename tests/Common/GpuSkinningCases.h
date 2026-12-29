#pragma once

// The cases of the skinned shader with the caller's own draws, run by both GPU backends

#include <BECore/Model/GltfImport.h>
#include <BECore/Model/ModelPose.h>
#include <BECore/Model/ModelRenderData.h>
#include <Common/GpuSingleDraw.h>
#include <Common/GpuSurfaceCases.h>
#include <Common/TestFiles.h>
#include <cstdlib>

namespace BECore::Tests::GpuPass {

    /// Vertices and indices of quads that face the camera, each bound to joints of its own
    struct SkinnedQuads {
        /// A quad about @p center of the mesh's space, every vertex of it moved by the same influences
        SkinnedQuads& Add(const Vec2& center, const Vec2& half, const Array<uint8_t, 4>& joints, const Vec4& weights, float z = 0.0f) {
            const auto first = static_cast<uint32_t>(vertices.size());
            for (const Vec2& corner : {Vec2{-1.0f, -1.0f}, Vec2{1.0f, -1.0f}, Vec2{1.0f, 1.0f}, Vec2{-1.0f, 1.0f}}) {
                vertices.push_back(SkinnedVertex3D{{center.x + corner.x * half.x, center.y + corner.y * half.y, z}, {0.0f, 0.0f, 1.0f}, {0.5f, 0.5f}, joints, weights});
            }
            for (const uint32_t index : {0u, 1u, 2u, 0u, 2u, 3u}) {
                indices.push_back(first + index);
            }
            return *this;
        }

        Vector<SkinnedVertex3D> vertices;
        Vector<uint32_t> indices;
    };

    /// Draws skinned instances through the device. Positions after the model matrix are the world and the clip space at once
    struct SkinningPainter {
        explicit SkinningPainter(IRenderer& backend) : device(backend.GetGpuDevice()) {
            if (!device) {
                ADD_FAILURE() << "the backend has no GPU device";
                return;
            }
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device->CreatePipeline(Renderer3D::MakeSkinnedLitPipelineDesc());
            EXPECT_TRUE(made.has_value()) << made.error().c_str();
            if (made) {
                pipeline = std::move(*made);
            }
            const Array<uint8_t, kPixelChannels> pixel{255, 255, 255, 255};
            white = backend.CreateTexture(pixel.data(), 1, 1);
            depth = device->CreateDepthTexture(kWidth, kHeight);
        }

        [[nodiscard]] GpuFrameStorage AddPalette(const Vector<Mat4>& palette) const {
            return device->AddFrameStorage(BytesOfAll(palette), kJointStorageStride);
        }

        /// Opens a pass with the pipeline bound
        void Begin() const {
            device->BeginPass(LoadingPass(depth.Get()));
            Bind();
        }

        void Bind() const {
            device->SetPipeline(*pipeline);
            device->SetTexture(0, *white);
            device->SetTexture(1, *white);  // a normal map at a scale of 0
            for (uint32_t slot = 2; slot <= 4; ++slot) {
                device->SetTexture(slot, *white);  // the metallic-roughness, occlusion and emissive maps: the factors alone
            }
            device->SetTexture(5, *white);  // the environment's slot: the shader declares it, so a draw that leaves it unbound is dropped
            device->SetTexture(6, *white);  // the ambient occlusion's, the same
        }

        static FrameConstants LightFacing(const Vec3& toLight) {
            return {Mat4::Identity(), Vec4(toLight, 0.0f), Vec4(kSurfaceLight, kSurfaceLight, kSurfaceLight, 1.0f), Vec4(kSurfaceAmbient, kSurfaceAmbient, kSurfaceAmbient, 1.0f)};
        }

        void LightFrom(const Vec3& toLight) const {
            LitFrameConstants frame;
            frame.shadowed.lit = LightFacing(toLight);
            frame.cameraPosition = kFarCameraPosition;
            device->SetConstants(ConstantsSlot::Frame, BytesOf(frame));
        }

        void Draw(const SkinnedQuads& quads, const Vector<InstanceData>& instances) const {
            const GpuFrameInstances block = device->AddFrameInstances(BytesOfAll(instances), sizeof(InstanceData));
            device->SetFrameGeometry(BytesOfAll(quads.vertices), {quads.indices.data(), quads.indices.size()});
            device->SetFrameInstances(block, 0);
            device->DrawIndexedInstanced(static_cast<uint32_t>(quads.indices.size()), 0, 0, static_cast<uint32_t>(instances.size()));
        }

        IGpuDevice* device = nullptr;
        IntrusivePtr<IGpuPipeline> pipeline;
        IntrusivePtr<ITexture> white;
        IntrusivePtr<IGpuDepthTexture> depth;
    };

    /// The pixel of a point of the clip space
    inline void ExpectAt(const PixelBuffer& image, float x, float y, const Color& expected) {
        SCOPED_TRACE(::testing::Message() << "at (" << x << ", " << y << ")");
        ExpectPixel(image, static_cast<uint32_t>((x + 1.0f) * (kWidth / 2.0f)), static_cast<uint32_t>((1.0f - y) * (kHeight / 2.0f)), expected);
    }

    /// An instance whose model matrix is @p model, its joint matrices from @p firstJoint of the block on
    inline InstanceData SkinnedInstance(const Mat4& model, uint32_t firstJoint = 0) {
        InstanceData instance{.model = model};
        instance.params.x = static_cast<float>(firstJoint);
        return instance;
    }

    /// Every vertex goes where the weighted sum of its joints' matrices puts it, its normal with it, and the model matrix comes after
    inline void ExpectSkinnedVerticesToFollowTheirJoints(IRenderer& backend) {
        const SkinningPainter painter(backend);
        ASSERT_TRUE(painter.pipeline);
        const Vec3 front{0.0f, 0.0f, 1.0f};

        // A quad whose lower half follows joint 0 and upper half joint 1; a piece of all four influences, each weight another; a piece joint 4 turns
        SkinnedQuads quads;
        quads.Add({0.0f, -0.1f}, {0.1f, 0.1f}, {0, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f})
            .Add({0.0f, 0.1f}, {0.1f, 0.1f}, {1, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f})
            .Add({0.0f, -0.1f}, {0.1f, 0.1f}, {0, 1, 2, 3}, {0.125f, 0.25f, 0.5f, 0.125f})
            .Add({0.0f, 0.0f}, {0.2f, 0.2f}, {4, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f});
        constexpr float kTurn = std::numbers::pi_v<float> / 3.0f;
        const Vector<Mat4> palette{Mat4::Translation(Vec3{-0.5f, 0.0f, 0.0f}), Mat4::Translation(Vec3{0.5f, 0.0f, 0.0f}), Mat4::Translation(Vec3{0.0f, -0.8f, 0.0f}),
                                   Mat4::Translation(Vec3{0.8f, 0.0f, 0.0f}), Mat4::Translation(Vec3{-0.6f, -1.0f, 0.0f}) * Mat4::RotationY(kTurn)};

        const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
            const GpuFrameStorage joints = painter.AddPalette(palette);
            painter.Begin();
            painter.LightFrom(front);
            painter.device->SetFrameStorage(joints);
            painter.Draw(quads, {SkinnedInstance(Mat4::Translation(Vec3{0.0f, 0.4f, 0.5f}))});
            painter.device->EndPass();
        });

        const Color lit = ShadeOf(front, front);
        ExpectAt(image, -0.5f, 0.3f, lit);
        ExpectAt(image, 0.5f, 0.5f, lit);
        // Neither half went with the other's joint, and neither stayed
        ExpectAt(image, -0.5f, 0.5f, kBackground);
        ExpectAt(image, 0.5f, 0.3f, kBackground);
        ExpectAt(image, 0.0f, 0.5f, kBackground);
        // 0.125 of joint 0, 0.25 of 1, 0.5 of 2 and 0.125 of 3 move the third piece by (0.1625, -0.4)
        ExpectAt(image, 0.1625f, -0.1f, lit);
        ExpectAt(image, -0.6f, -0.6f, ShadeOf(Vec3{std::sin(kTurn), 0.0f, std::cos(kTurn)}, front));
        backend.WaitIdle();
    }

    /// The instances of one draw each take the matrices from their own first joint on, and each its own model matrix after them
    inline void ExpectInstancesOfOneDrawToTakeTheirOwnJoints(IRenderer& backend) {
        const SkinningPainter painter(backend);
        ASSERT_TRUE(painter.pipeline);
        const Vec3 front{0.0f, 0.0f, 1.0f};
        SkinnedQuads quad;
        quad.Add({0.0f, 0.0f}, {0.1f, 0.1f}, {1, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f});
        // Two palettes of two joints: the quad follows the second of each
        const Vector<Mat4> palettes{Mat4::Translation(Vec3{0.0f, 0.8f, 0.0f}), Mat4::Translation(Vec3{-0.3f, 0.0f, 0.0f}), Mat4::Translation(Vec3{0.0f, -0.8f, 0.0f}),
                                    Mat4::Translation(Vec3{0.5f, 0.0f, 0.0f})};

        const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
            const GpuFrameStorage joints = painter.AddPalette(palettes);
            painter.Begin();
            painter.LightFrom(front);
            painter.device->SetFrameStorage(joints);
            painter.Draw(quad, {SkinnedInstance(Mat4::Translation(Vec3{0.0f, 0.0f, 0.5f}) * Mat4::Scale(Vec3{2.0f, 2.0f, 1.0f})), SkinnedInstance(Mat4::Translation(Vec3{0.0f, 0.5f, 0.5f}), 2)});
            painter.device->EndPass();
        });

        const Color lit = ShadeOf(front, front);
        // Scaled after the joint moved it, so twice as far
        ExpectAt(image, -0.6f, 0.0f, lit);
        ExpectAt(image, -0.3f, 0.0f, kBackground);
        ExpectAt(image, 0.5f, 0.5f, lit);
        ExpectAt(image, 0.5f, 0.0f, kBackground);
        backend.WaitIdle();
    }

    /// Every draw reads the block bound at it and the Frame block set last, over passes, changes of pipeline and frames still in flight
    inline void ExpectEveryDrawToReadTheStorageBoundAtIt(IRenderer& backend) {
        const SkinningPainter painter(backend);
        const SurfacePainter plain(backend, false);
        ASSERT_TRUE(painter.pipeline && plain.pipeline);
        const Vec3 front{0.0f, 0.0f, 1.0f};
        const Vec3 slanted{0.6f, 0.0f, 0.8f};
        SkinnedQuads quad;
        quad.Add({0.0f, 0.0f}, {0.1f, 0.1f}, {0, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f});
        const IntrusivePtr<Mesh> still = Mesh::Create(*painter.device, QuadData(-0.1f, -0.1f, 0.1f, 0.1f, 0.0f));
        // A pipeline with a Draw block, which Metal numbers where it numbers the storage block of a skinned one
        std::expected<IntrusivePtr<IGpuPipeline>, String> single = painter.device->CreatePipeline(GpuSingleDraw::MakeSingleLitPipelineDesc());
        ASSERT_TRUE(single.has_value()) << single.error().c_str();
        const auto at = [](float x, float y) { return Mat4::Translation(Vec3{x, y, 0.5f}); };
        // More Frame blocks than the Vulkan backend keeps in one buffer
        constexpr uint32_t kManyBlocks = 70;
        constexpr uint32_t kFramesBefore = 4;

        for (uint32_t frame = 0; frame < kFramesBefore; ++frame) {
            backend.BeginFrame(kBackground);
            const GpuFrameStorage joints = painter.AddPalette({at(0.0f, 0.0f)});
            painter.Begin();
            painter.LightFrom(front);
            painter.device->SetFrameStorage(joints);
            painter.Draw(quad, {SkinnedInstance(Mat4::Identity())});
            painter.device->EndPass();
            backend.Present();
        }

        const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
            const GpuFrameStorage left = painter.AddPalette({Mat4::Translation(Vec3{-0.5f, 0.5f, 0.0f})});
            const GpuFrameStorage right = painter.AddPalette({Mat4::Translation(Vec3{0.5f, 0.5f, 0.0f})});
            painter.Begin();
            painter.LightFrom(front);
            painter.device->SetFrameStorage(left);
            painter.Draw(quad, {SkinnedInstance(at(0.0f, 0.0f))});
            painter.device->SetFrameStorage(right);
            painter.Draw(quad, {SkinnedInstance(at(0.0f, 0.0f))});
            // Pipelines without storage between two with it: the block stays bound
            painter.device->SetPipeline(*plain.pipeline);
            plain.LightFrom(front);
            plain.Draw(*still, InstanceData{.model = at(-0.5f, -0.5f)}, *plain.white, *plain.white);
            painter.device->SetPipeline(**single);
            painter.device->SetConstants(ConstantsSlot::Frame, BytesOf(SkinningPainter::LightFacing(front)));
            const GpuSingleDraw::SingleDrawConstants draw{at(0.0f, 0.5f), Vec4{1.0f, 1.0f, 1.0f, 1.0f}};
            painter.device->SetConstants(ConstantsSlot::Draw, BytesOf(draw));
            painter.device->SetVertexBuffer(still->GetVertexBuffer());
            painter.device->SetIndexBuffer(still->GetIndexBuffer(), Mesh::GetIndexType());
            painter.device->DrawIndexed(still->IndexCount(), 0, 0);
            painter.Bind();
            painter.LightFrom(front);
            painter.Draw(quad, {SkinnedInstance(at(0.0f, -1.0f))});
            for (uint32_t i = 0; i < kManyBlocks; ++i) {
                painter.LightFrom(front);
            }
            painter.LightFrom(slanted);
            painter.Draw(quad, {SkinnedInstance(at(0.0f, -0.5f))});
            painter.device->EndPass();
            painter.Begin();
            painter.LightFrom(front);
            painter.device->SetFrameStorage(left);
            painter.Draw(quad, {SkinnedInstance(at(0.5f, -0.5f))});
            painter.device->EndPass();
        });

        const Color lit = ShadeOf(front, front);
        ExpectAt(image, -0.5f, 0.5f, lit);
        ExpectAt(image, 0.5f, 0.5f, lit);
        ExpectAt(image, -0.5f, -0.5f, lit);
        // The single-draw pipeline stays Lambert
        ExpectAt(image, 0.0f, 0.5f, Lit(kUntinted, kUntinted, kSurfaceAmbient + kSurfaceLight));
        ExpectAt(image, 0.5f, -0.5f, lit);
        ExpectAt(image, 0.5f, 0.0f, ShadeOf(front, slanted));
        ExpectAt(image, 0.0f, 0.0f, lit);  // the left block again, in a later pass, on an instance at (0.5, -0.5)
        ExpectAt(image, -0.5f, 0.0f, kBackground);
        // The textures are destroyed here, which a GPU still drawing with them does not allow
        backend.WaitIdle();
    }

    /// One shadowed Render() of Renderer3D: a skinned occluder in two poses over a floor that is half static and half skinned. Each pose casts
    /// its own shadow, none falls where the mesh at rest would cast one, and the skinned floor receives it where its pose put it
    inline void ExpectASkinnedMeshToCastAndReceiveTheShadowOfItsPose(IRenderer& backend) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        const auto makeSkinned = [device](const SkinnedQuads& quads) {
            return Mesh::CreateSkinned(*device, {quads.vertices.data(), quads.vertices.size()}, {quads.indices.data(), quads.indices.size()});
        };
        // At rest above the middle of the floor; its second joint carries it to one side
        SkinnedQuads occluderQuad;
        occluderQuad.Add({0.0f, 1.5f}, {0.4f, 0.25f}, {1, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f}, 2.0f);
        // The right half of the floor, at rest far below the picture
        SkinnedQuads floorQuad;
        floorQuad.Add({1.25f, -8.0f}, {1.25f, 1.0f}, {0, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f});
        const IntrusivePtr<Mesh> occluder = makeSkinned(occluderQuad);
        const IntrusivePtr<Mesh> rightFloor = makeSkinned(floorQuad);
        const IntrusivePtr<Mesh> leftFloor = Mesh::Create(*device, QuadData(-2.5f, -1.0f, 0.0f, 1.0f, 0.0f));
        ASSERT_TRUE(occluder && rightFloor && leftFloor);

        const Vector<Mat4> toLeft{Mat4::Identity(), Mat4::Translation(Vec3{-1.5f, 0.0f, 0.0f})};
        const Vector<Mat4> toRight{Mat4::Identity(), Mat4::Translation(Vec3{1.5f, 0.0f, 0.0f})};
        const Vector<Mat4> raised{Mat4::Translation(Vec3{0.0f, 8.0f, 0.0f})};
        Scene3D scene;
        scene.light.direction = Vec3{0.0f, -1.0f, -1.0f};
        scene.light.intensity = kSurfaceLight;
        // The filter reaches a texel further down the slanted floor than the default bias covers at this resolution
        scene.light.shadow = DirectionalShadow{.radius = 5.0f, .resolution = 256, .bias = 0.15f};
        scene.ambient.intensity = kSurfaceAmbient;
        scene.instances.push_back(MeshInstance{occluder.Get(), Material{}, Mat4::Identity(), {toLeft.data(), toLeft.size()}});
        scene.instances.push_back(MeshInstance{leftFloor.Get(), Material{}, Mat4::Identity()});
        scene.instances.push_back(MeshInstance{occluder.Get(), Material{}, Mat4::Identity(), {toRight.data(), toRight.size()}});
        scene.instances.push_back(MeshInstance{rightFloor.Get(), Material{}, Mat4::Identity(), {raised.data(), raised.size()}});

        Renderer3D renderer3D;
        const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
            PassDesc pass;
            pass.colorLoadOp = PassLoadOp::Load;
            const std::expected<void, String> drawn = renderer3D.Render(backend, scene, pass);
            EXPECT_TRUE(drawn.has_value()) << drawn.error().c_str();
        });

        const Vec3 toLight = -scene.light.direction.Normalized();
        const Vec3 facing{0.0f, 0.0f, 1.0f};
        // The pixel's own view of the plane z = 0; a shadow takes the sun's specular too
        const auto litAt = [&](uint32_t x, uint32_t y, bool shadow) {
            const Vec3 toViewer = GpuLook::ToViewerAtPixel(scene.camera, kWidth, kHeight, x, y, facing, 0.0f);
            const float sun = shadow ? 0.0f : kSurfaceLight;
            return Lit(kUntinted, kUntinted, kSurfaceAmbient + sun * LambertTerm(facing, toLight), GpuLook::Specular(kSurfaceAmbient, sun, facing, toViewer, toLight));
        };
        const auto expectLit = [&](uint32_t x, uint32_t y, bool shadow) { ExpectPixel(image, x, y, litAt(x, y, shadow)); };
        // The occluders themselves, in the top rows
        expectLit(11, 3, false);
        expectLit(52, 3, false);
        ExpectPixel(image, 32, 3, kBackground);
        // Their shadows, on the static half and on the skinned one
        expectLit(19, 28, true);
        expectLit(44, 28, true);
        // Where the occluder at rest would cast its own
        expectLit(30, 28, false);
        expectLit(33, 28, false);
        expectLit(19, 19, false);
        expectLit(44, 19, false);
        backend.WaitIdle();
        renderer3D.Reset();
    }

    /// Something was drawn over the background there
    inline void ExpectCovered(const PixelBuffer& image, uint32_t x, uint32_t y) {
        const size_t offset = (static_cast<size_t>(y) * image.width + x) * kPixelChannels;
        ASSERT_LE(offset + kPixelChannels, image.rgba.size());
        const Array<uint8_t, 3> background{kBackground.r, kBackground.g, kBackground.b};
        int difference = 0;
        for (size_t channel = 0; channel < background.size(); ++channel) {
            difference += std::abs(static_cast<int>(image.rgba[offset + channel]) - static_cast<int>(background[channel]));
        }
        EXPECT_GT(difference, 3 * kPixelTolerance) << "only the background at pixel (" << x << ", " << y << ")";
    }

    /// The sample model in the source tree, which a page has not: it preloads the file (CMakeLists.txt of its folder)
    inline Path SampleModelSourceFile() {
        return Path(__FILE__).Parent().Parent() / "BECore" / "ModelData" / "sample_rig.glb";
    }

    /// The sample model (tests/BECore/ModelData/make_sample_glb.py) from its file to the screen: the bar stands at rest, `bend` at 1 s lays its
    /// upper half out to the left, and the plate no joint moves stays
    inline void ExpectTheSampleModelToBeDrawnInItsPose(IRenderer& backend, const Path& file) {
        const Vector<uint8_t> bytes = ReadFileBytes(file);
        const std::expected<ModelData, String> imported = ImportGlb({bytes.data(), bytes.size()});
        ASSERT_TRUE(imported.has_value()) << imported.error().c_str();
        const ModelData& model = *imported;
        ASSERT_FALSE(model.skins.empty() || model.clips.empty());
        const std::expected<IntrusivePtr<ModelRenderData>, String> made = ModelRenderData::Create(backend, model);
        ASSERT_TRUE(made.has_value()) << made.error().c_str();

        Scene3D scene;
        scene.camera.position = Vec3{0.0f, 1.0f, 4.0f};
        scene.camera.target = Vec3{0.0f, 1.0f, 0.0f};
        scene.camera.fovYRadians = std::numbers::pi_v<float> * 2.0f / 9.0f;
        scene.light.direction = Vec3{0.0f, -0.6f, -0.8f};
        scene.light.intensity = kSurfaceLight;
        scene.ambient.intensity = kSurfaceAmbient;
        // The plate's factor of the file, in no texture
        const Color plateTint{LinearToSrgb(0.25f), LinearToSrgb(0.25f), LinearToSrgb(0.25f), 255};
        // The plate lies in the plane y = 0 and faces up
        const Vec3 up{0.0f, 1.0f, 0.0f};
        const Vec3 toLight = -scene.light.direction.Normalized();
        const Color plate = Lit(kUntinted, plateTint, kSurfaceAmbient + kSurfaceLight * LambertTerm(up, toLight),
                                GpuLook::Specular(kSurfaceAmbient, kSurfaceLight, up, GpuLook::ToViewerAtPixel(scene.camera, kWidth, kHeight, 37, 40, up, 0.0f), toLight));

        Renderer3D renderer3D;
        ModelPose pose;
        Vector<Mat4> world;
        Vector<Vector<Mat4>> palettes(model.skins.size());
        const auto draw = [&](float bendTime) {
            ResetToRest(model, pose);
            SampleClip(model.clips[0], bendTime, pose);
            ComputeWorldMatrices(model, pose, world);
            ComputeSkinPalette(model.skins[0], {world.data(), world.size()}, palettes[0]);
            scene.instances.clear();
            (*made)->AppendInstances(model, {world.data(), world.size()}, {palettes.data(), palettes.size()}, Mat4::Identity(), scene.instances);
            return CaptureFrame(backend, kBackground, [&] {
                PassDesc pass;
                pass.colorLoadOp = PassLoadOp::Load;
                const std::expected<void, String> drawn = renderer3D.Render(backend, scene, pass);
                EXPECT_TRUE(drawn.has_value()) << drawn.error().c_str();
            });
        };

        // Near the top of the bar at rest, and where the bend takes that point: at the height of the second joint, to the left
        const PixelBuffer rest = draw(0.0f);
        ExpectCovered(rest, 32, 10);
        ExpectPixel(rest, 18, 24, kBackground);
        ExpectPixel(rest, 37, 40, plate);
        const PixelBuffer bent = draw(1.0f);
        ExpectCovered(bent, 18, 24);
        ExpectPixel(bent, 32, 10, kBackground);
        ExpectPixel(bent, 37, 40, plate);
        // The textures of the model are destroyed here, which a GPU still drawing with them does not allow
        backend.WaitIdle();
        renderer3D.Reset();
    }

}  // namespace BECore::Tests::GpuPass
