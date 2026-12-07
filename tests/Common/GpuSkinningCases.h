#pragma once

// The cases of the skinned shader with the caller's own draws, run by both GPU backends

#include <Common/GpuSurfaceCases.h>

namespace BECore::Tests::GpuPass {

    /// Vertices and indices of quads that face the camera, each bound to joints of its own
    struct SkinnedQuads {
        /// A quad about @p center of the mesh's space, every vertex of it moved by the same influences
        SkinnedQuads& Add(const Vec2& center, const Vec2& half, const Array<uint8_t, 4>& joints, const Vec4& weights) {
            const auto first = static_cast<uint32_t>(vertices.size());
            for (const Vec2& corner : {Vec2{-1.0f, -1.0f}, Vec2{1.0f, -1.0f}, Vec2{1.0f, 1.0f}, Vec2{-1.0f, 1.0f}}) {
                vertices.push_back(SkinnedVertex3D{{center.x + corner.x * half.x, center.y + corner.y * half.y, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 0.5f}, joints, weights});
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
        }

        void LightFrom(const Vec3& toLight) const {
            const FrameConstants frame{Mat4::Identity(), Vec4(toLight, 0.0f), Vec4(kSurfaceLight, kSurfaceLight, kSurfaceLight, 1.0f), Vec4(kSurfaceAmbient, kSurfaceAmbient, kSurfaceAmbient, 1.0f)};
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
        std::expected<IntrusivePtr<IGpuPipeline>, String> single = painter.device->CreatePipeline(Renderer3D::MakeLitPipelineDesc());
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
            painter.LightFrom(front);
            const DrawConstants draw{at(0.0f, 0.5f), Vec4{1.0f, 1.0f, 1.0f, 1.0f}};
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
        ExpectAt(image, 0.0f, 0.5f, lit);
        ExpectAt(image, 0.5f, -0.5f, lit);
        ExpectAt(image, 0.5f, 0.0f, ShadeOf(front, slanted));
        ExpectAt(image, 0.0f, 0.0f, lit);  // the left block again, in a later pass, on an instance at (0.5, -0.5)
        ExpectAt(image, -0.5f, 0.0f, kBackground);
        // The textures are destroyed here, which a GPU still drawing with them does not allow
        backend.WaitIdle();
    }

}  // namespace BECore::Tests::GpuPass
