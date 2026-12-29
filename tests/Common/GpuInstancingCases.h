#pragma once

#include <Common/GpuLook.h>
#include <Common/GpuPassCases.h>
#include <Common/GpuSingleDraw.h>
#include <numbers>

namespace BECore::Tests::GpuPass {

    /// The bytes of @p values, as AddFrameInstances() takes them
    template <typename T>
    Span<const std::byte> BytesOfAll(const Vector<T>& values) {
        return {reinterpret_cast<const std::byte*>(values.data()), values.size() * sizeof(T)};
    }

    // The quarters of the atlas, in UV (xy: where it starts, zw: its size), and their colours
    inline const Vec4 kTopLeftPart{0.0f, 0.0f, 0.5f, 0.5f};
    inline const Vec4 kTopRightPart{0.5f, 0.0f, 0.5f, 0.5f};
    inline const Vec4 kBottomLeftPart{0.0f, 0.5f, 0.5f, 0.5f};
    inline const Vec4 kBottomRightPart{0.5f, 0.5f, 0.5f, 0.5f};
    inline const Color kUntinted{255, 255, 255, 255};
    inline const Color kTopLeftTexel{200, 40, 40, 255};
    inline const Color kTopRightTexel{40, 180, 60, 255};
    inline const Color kBottomLeftTexel{200, 60, 200, 255};
    inline const Color kBottomRightTexel{220, 200, 40, 255};

    inline IntrusivePtr<ITexture> MakeAtlas(IRenderer& backend) {
        constexpr uint32_t kSide = 8;
        Vector<uint8_t> pixels;
        for (uint32_t y = 0; y < kSide; ++y) {
            for (uint32_t x = 0; x < kSide; ++x) {
                const bool top = y < kSide / 2;
                const bool left = x < kSide / 2;
                const Color& color = top ? (left ? kTopLeftTexel : kTopRightTexel) : (left ? kBottomLeftTexel : kBottomRightTexel);
                for (const uint8_t channel : {color.r, color.g, color.b, color.a}) {
                    pixels.push_back(channel);
                }
            }
        }
        return backend.CreateTexture(pixels.data(), kSide, kSide, TextureMips::None());
    }

    /// What a surface of @p texel and @p tint shows in the share @p light of a white light, and @p specular of it besides (`GpuLook.h`)
    inline Color Lit(const Color& texel, const Color& tint, float light, float specular = 0.0f) {
        const Vec4 surface = ColorToLinear(texel);
        const Vec4 factor = ColorToLinear(tint);
        return {LinearToSrgb(surface.x * factor.x * light + specular), LinearToSrgb(surface.y * factor.y * light + specular), LinearToSrgb(surface.z * factor.z * light + specular), 255};
    }

    /// What the default material gives besides its diffuse to a surface of the normal @p normal in a frame of the shares @p ambient and
    /// @p light of the sun that comes from @p toLight, seen by the camera of `GpuLook::kFarCamera`
    inline float Specular(float ambient, float light, const Vec3& normal, const Vec3& toLight) {
        return GpuLook::Specular(ambient, light, normal, GpuLook::kToFarCamera, toLight);
    }

    inline constexpr Vec4 kFarCameraPosition{0.0f, 0.0f, GpuLook::kFarCamera, 1.0f};

    /// Instances of one draw each stand at their own place, turned their own way, with their own tint and part of the atlas; the first
    /// instance of the bind and the count of the draw leave the others out. A block draws right although a larger one, which makes the device
    /// grow its memory, is added behind it, and every frame draws its own data. @p framesInFlight is that of the backend
    inline void ExpectInstancesToHaveTheirOwnPlaceTintAndPartOfTheAtlas(IRenderer& backend, uint32_t framesInFlight) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        const std::expected<IntrusivePtr<IGpuPipeline>, String> pipeline = device->CreatePipeline(Renderer3D::MakeInstancedLitPipelineDesc());
        ASSERT_TRUE(pipeline.has_value()) << pipeline.error().c_str();
        const IntrusivePtr<Mesh> quad = Mesh::Create(*device, QuadData(-1.0f, -1.0f, 1.0f, 1.0f, 0.0f));
        const IntrusivePtr<ITexture> atlas = MakeAtlas(backend);
        const IntrusivePtr<IGpuDepthTexture> depth = device->CreateDepthTexture(kWidth, kHeight);

        constexpr float kAmbientShare = 0.4f;
        constexpr float kLightShare = 0.6f;
        constexpr float kHalf = 0.25f;  // of an instance in clip space: 8 pixels to each side and 6 up and down
        constexpr float kQuarterTurn = std::numbers::pi_v<float> / 2.0f;
        constexpr float kSixthTurn = std::numbers::pi_v<float> / 3.0f;  // its cosine is one half
        LitFrameConstants frame;
        frame.shadowed.lit = {Mat4::Identity(), Vec4(0.0f, 0.0f, 1.0f, 0.0f), Vec4(kLightShare, kLightShare, kLightShare, 1.0f), Vec4(kAmbientShare, kAmbientShare, kAmbientShare, 1.0f)};
        frame.cameraPosition = kFarCameraPosition;
        const Vec3 front{0.0f, 0.0f, 1.0f};
        const Vec3 turnedUp{std::sin(kSixthTurn), 0.0f, std::cos(kSixthTurn)};
        const float frontSpecular = Specular(kAmbientShare, kLightShare, front, front);
        const float turnedSpecular = Specular(kAmbientShare, kLightShare, turnedUp, front);

        // A grid of three by two places, their middles at the pixels 12, 32 and 52 by 12 and 36
        const auto at = [&](float x, float y, const Vec4& part, const Mat4& turn = Mat4::Identity()) {
            return InstanceData{.model = Mat4::Translation(Vec3{x, y, 0.5f}) * turn * Mat4::Scale(Vec3{kHalf, kHalf, 1.0f}), .uvRect = part};
        };
        constexpr float kSide = 0.625f;
        constexpr float kRow = 0.5f;

        for (uint32_t round = 0; round <= framesInFlight; ++round) {
            SCOPED_TRACE(::testing::Message() << "frame " << round);
            const Color& tint = round % 2 == 0 ? kOrange : kGrey;
            // The first and the last stand at a place that has to stay empty
            Vector<InstanceData> block{at(-kSide, kRow, kTopLeftPart),
                                       at(0.0f, kRow, kTopRightPart),
                                       at(kSide, kRow, kBottomLeftPart),
                                       at(-kSide, -kRow, Vec4{0.0f, 0.0f, 1.0f, 1.0f}, Mat4::RotationZ(kQuarterTurn)),
                                       at(0.0f, -kRow, kTopLeftPart, Mat4::RotationY(kSixthTurn)),
                                       at(-kSide, kRow, kTopLeftPart)};
            block[2].tint = ColorToLinear(tint);
            // Its other instances would cover the whole output
            Vector<InstanceData> large(20000);
            large.back() = at(kSide, -kRow, kBottomRightPart);

            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                const GpuFrameInstances first = device->AddFrameInstances(BytesOfAll(block), sizeof(InstanceData));
                const GpuFrameInstances second = device->AddFrameInstances(BytesOfAll(large), sizeof(InstanceData));
                PassDesc pass;
                pass.colorLoadOp = PassLoadOp::Load;
                pass.depth = PassDepth{depth.Get(), PassLoadOp::Clear, 1.0f};
                device->BeginPass(pass);
                device->SetPipeline(**pipeline);
                device->SetConstants(ConstantsSlot::Frame, BytesOf(frame));
                device->SetTexture(0, *atlas);
                device->SetTexture(1, *atlas);  // the environment's slot: the shader declares it, so a draw that leaves it unbound is dropped
                device->SetTexture(2, *atlas);  // the ambient occlusion's, the same
                device->SetVertexBuffer(quad->GetVertexBuffer());
                device->SetIndexBuffer(quad->GetIndexBuffer(), Mesh::GetIndexType());
                device->SetFrameInstances(first, 1);
                device->DrawIndexedInstanced(quad->IndexCount(), 0, 0, 4);
                device->SetFrameInstances(second, second.count - 1);
                device->DrawIndexedInstanced(quad->IndexCount(), 0, 0, 1);
                device->EndPass();
            });

            ExpectPixel(image, 12, 12, kBackground);
            ExpectPixel(image, 32, 12, Lit(kTopRightTexel, kUntinted, 1.0f, frontSpecular));
            ExpectPixel(image, 52, 12, Lit(kBottomLeftTexel, tint, 1.0f, frontSpecular));
            // The whole atlas a quarter turn counter-clockwise: columns taken for rows would turn it the other way
            ExpectPixel(image, 8, 33, Lit(kTopRightTexel, kUntinted, 1.0f, frontSpecular));
            ExpectPixel(image, 16, 33, Lit(kBottomRightTexel, kUntinted, 1.0f, frontSpecular));
            ExpectPixel(image, 8, 39, Lit(kTopLeftTexel, kUntinted, 1.0f, frontSpecular));
            ExpectPixel(image, 16, 39, Lit(kBottomLeftTexel, kUntinted, 1.0f, frontSpecular));
            // Its normal turns with it, and its place does not tilt it
            ExpectPixel(image, 32, 36, Lit(kTopLeftTexel, kUntinted, kAmbientShare + kLightShare * 0.5f, turnedSpecular));
            ExpectPixel(image, 52, 36, Lit(kBottomRightTexel, kUntinted, 1.0f, frontSpecular));
        }
        // The textures are destroyed here, which a GPU still drawing with them does not allow
        backend.WaitIdle();
    }

    /// A buffer made once is drawn from two first instances, in two passes of each frame, in the place of a frame block and with a block in its
    /// place (the later call owns the binding), and SetPipeline() keeps it. In the last frame the caller releases it between the bind and the
    /// draw. @p framesInFlight is that of the backend
    inline void ExpectAnInstanceBufferToDrawFromAnyFirstInstanceInAnyFrame(IRenderer& backend, uint32_t framesInFlight) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        const std::expected<IntrusivePtr<IGpuPipeline>, String> pipeline = device->CreatePipeline(Renderer3D::MakeInstancedLitPipelineDesc());
        ASSERT_TRUE(pipeline.has_value()) << pipeline.error().c_str();
        const IntrusivePtr<Mesh> quad = Mesh::Create(*device, QuadData(-1.0f, -1.0f, 1.0f, 1.0f, 0.0f));
        const IntrusivePtr<ITexture> atlas = MakeAtlas(backend);
        const IntrusivePtr<IGpuDepthTexture> depth = device->CreateDepthTexture(kWidth, kHeight);

        constexpr float kAmbientShare = 0.4f;
        constexpr float kLightShare = 0.6f;
        constexpr float kHalf = 0.25f;
        constexpr float kSide = 0.625f;
        constexpr float kRow = 0.5f;
        LitFrameConstants frame;
        frame.shadowed.lit = {Mat4::Identity(), Vec4(0.0f, 0.0f, 1.0f, 0.0f), Vec4(kLightShare, kLightShare, kLightShare, 1.0f), Vec4(kAmbientShare, kAmbientShare, kAmbientShare, 1.0f)};
        frame.cameraPosition = kFarCameraPosition;
        const float specular = Specular(kAmbientShare, kLightShare, Vec3{0.0f, 0.0f, 1.0f}, Vec3{0.0f, 0.0f, 1.0f});

        // The places of the grid of ExpectInstancesToHaveTheirOwnPlaceTintAndPartOfTheAtlas(): the first and the third stay empty
        const auto at = [&](float x, float y, const Vec4& part) { return InstanceData{.model = Mat4::Translation(Vec3{x, y, 0.5f}) * Mat4::Scale(Vec3{kHalf, kHalf, 1.0f}), .uvRect = part}; };
        const Vector<InstanceData> kept{at(-kSide, kRow, kTopLeftPart), at(0.0f, kRow, kTopRightPart), at(kSide, kRow, kBottomLeftPart), at(-kSide, -kRow, kBottomRightPart)};
        const Vector<InstanceData> block{at(0.0f, -kRow, kTopLeftPart)};
        const BufferDesc desc{BufferUsage::Vertex, static_cast<uint32_t>(kept.size() * sizeof(InstanceData)), "InstancingCases"_intern};
        IntrusivePtr<IGpuBuffer> buffer = device->CreateBuffer(desc, BytesOfAll(kept));
        ASSERT_TRUE(buffer);
        IntrusivePtr<IGpuBuffer> later;

        const auto bind = [&]() {
            device->SetPipeline(**pipeline);
            device->SetConstants(ConstantsSlot::Frame, BytesOf(frame));
            device->SetTexture(0, *atlas);
            device->SetTexture(1, *atlas);  // the environment's slot
            device->SetTexture(2, *atlas);  // the ambient occlusion's
            device->SetVertexBuffer(quad->GetVertexBuffer());
            device->SetIndexBuffer(quad->GetIndexBuffer(), Mesh::GetIndexType());
        };

        for (uint32_t round = 0; round <= framesInFlight; ++round) {
            SCOPED_TRACE(::testing::Message() << "frame " << round);
            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                const GpuFrameInstances instances = device->AddFrameInstances(BytesOfAll(block), sizeof(InstanceData));
                PassDesc pass;
                pass.colorLoadOp = PassLoadOp::Load;
                pass.depth = PassDepth{depth.Get(), PassLoadOp::Clear, 1.0f};
                device->BeginPass(pass);
                bind();
                device->SetFrameInstances(instances, 0);
                device->SetInstanceBuffer(*buffer, sizeof(InstanceData), 1);
                device->DrawIndexedInstanced(quad->IndexCount(), 0, 0, 1);
                device->SetInstanceBuffer(*buffer, sizeof(InstanceData), 0);
                device->SetFrameInstances(instances, 0);
                device->DrawIndexedInstanced(quad->IndexCount(), 0, 0, 1);
                device->EndPass();

                pass.depth = PassDepth{depth.Get(), PassLoadOp::Load, 1.0f};
                device->BeginPass(pass);
                device->SetInstanceBuffer(*buffer, sizeof(InstanceData), 3);
                bind();
                if (round == framesInFlight) {
                    buffer = {};
                    // A buffer made now may get the memory of a released one, and the draw would show other places
                    const Vector<InstanceData> other(kept.size(), at(kSide, -kRow, kTopLeftPart));
                    later = device->CreateBuffer(desc, BytesOfAll(other));
                }
                device->DrawIndexedInstanced(quad->IndexCount(), 0, 0, 1);
                device->EndPass();
            });

            ExpectPixel(image, 12, 12, kBackground);
            ExpectPixel(image, 32, 12, Lit(kTopRightTexel, kUntinted, 1.0f, specular));
            ExpectPixel(image, 52, 12, kBackground);
            ExpectPixel(image, 12, 36, Lit(kBottomRightTexel, kUntinted, 1.0f, specular));
            ExpectPixel(image, 32, 36, Lit(kTopLeftTexel, kUntinted, 1.0f, specular));
            ExpectPixel(image, 52, 36, kBackground);
        }
        backend.WaitIdle();
    }

    /// One block holds the casters and the receiver of a shadow: an instanced depth-only pass draws the casters into the map, and the instanced
    /// shadowed pass shows their shadows on the receiver. A larger block added between the passes, which makes the device grow its memory,
    /// leaves the first one as it was. @p framesInFlight is that of the backend
    inline void ExpectAnInstancedDepthPassToShadowWhatTheSameBlockDraws(IRenderer& backend, uint32_t framesInFlight) {
        IGpuDevice* device = backend.GetGpuDevice();
        ASSERT_NE(device, nullptr);
        const std::expected<IntrusivePtr<IGpuPipeline>, String> casting = device->CreatePipeline(Renderer3D::MakeInstancedShadowDepthPipelineDesc());
        ASSERT_TRUE(casting.has_value()) << casting.error().c_str();
        const std::expected<IntrusivePtr<IGpuPipeline>, String> shadowed = device->CreatePipeline(Renderer3D::MakeInstancedShadowedLitPipelineDesc());
        ASSERT_TRUE(shadowed.has_value()) << shadowed.error().c_str();
        const IntrusivePtr<Mesh> quad = Mesh::Create(*device, QuadData(-1.0f, -1.0f, 1.0f, 1.0f, 0.0f));
        const IntrusivePtr<ITexture> atlas = MakeAtlas(backend);
        const IntrusivePtr<IGpuDepthTexture> depth = device->CreateDepthTexture(kWidth, kHeight);
        constexpr uint32_t kMapSize = 32;
        const IntrusivePtr<IGpuDepthTexture> map = device->CreateDepthTexture(kMapSize, kMapSize);

        constexpr float kAmbientShare = 0.4f;
        constexpr float kLightShare = 0.6f;
        constexpr float kLambert = 0.8f;
        // The light sees clip space twice as large: the map covers the middle half of the output each way
        const ShadowPassConstants light{Mat4::Scale(Vec3{2.0f, 2.0f, 1.0f})};
        LitFrameConstants frame;
        frame.shadowed.lit = {Mat4::Identity(), Vec4(0.6f, 0.0f, kLambert, 0.0f), Vec4(kLightShare, kLightShare, kLightShare, 1.0f), Vec4(kAmbientShare, kAmbientShare, kAmbientShare, 1.0f)};
        frame.shadowed.lightViewProjection = light.lightViewProjection;
        frame.shadowed.shadowParams = Vec4(1.0f / static_cast<float>(kMapSize), 0.02f, 0.0f, 0.0f);
        frame.cameraPosition = kFarCameraPosition;
        const Vec3 toLight{0.6f, 0.0f, kLambert};
        const Color lit = Lit(kBottomRightTexel, kOrange, kAmbientShare + kLightShare * kLambert, Specular(kAmbientShare, kLightShare, Vec3{0.0f, 0.0f, 1.0f}, toLight));
        // The shadow takes the sun's whole share, the specular too
        const Color dark = Lit(kBottomRightTexel, kOrange, kAmbientShare, Specular(kAmbientShare, 0.0f, Vec3{0.0f, 0.0f, 1.0f}, toLight));

        const auto caster = [](float x, float y) { return InstanceData{.model = Mat4::Translation(Vec3{x, y, 0.25f}) * Mat4::Scale(Vec3{0.125f, 0.125f, 1.0f})}; };
        const Vector<InstanceData> large(20000);

        for (uint32_t round = 0; round <= framesInFlight; ++round) {
            SCOPED_TRACE(::testing::Message() << "frame " << round);
            // The casters stand on one diagonal in one frame and on the other in the next
            const float side = round % 2 == 0 ? 1.0f : -1.0f;
            const Vector<InstanceData> block{InstanceData{.model = Mat4::Translation(Vec3{0.0f, 0.0f, 0.5f}), .tint = ColorToLinear(kOrange), .uvRect = kBottomRightPart}, caster(-0.25f * side, 0.25f),
                                             caster(0.25f * side, -0.25f)};

            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                const GpuFrameInstances instances = device->AddFrameInstances(BytesOfAll(block), sizeof(InstanceData));

                PassDesc mapPass;
                mapPass.colorAttachment = false;
                mapPass.depth = PassDepth{map.Get(), PassLoadOp::Clear, 1.0f};
                device->BeginPass(mapPass);
                device->SetPipeline(**casting);
                device->SetConstants(ConstantsSlot::Frame, BytesOf(light));
                device->SetVertexBuffer(quad->GetVertexBuffer());
                device->SetIndexBuffer(quad->GetIndexBuffer(), Mesh::GetIndexType());
                device->SetFrameInstances(instances, 1);
                device->DrawIndexedInstanced(quad->IndexCount(), 0, 0, 2);
                device->EndPass();

                EXPECT_FALSE(device->AddFrameInstances(BytesOfAll(large), sizeof(InstanceData)).Empty());

                PassDesc pass;
                pass.colorLoadOp = PassLoadOp::Load;
                pass.depth = PassDepth{depth.Get(), PassLoadOp::Clear, 1.0f};
                device->BeginPass(pass);
                device->SetPipeline(**shadowed);
                device->SetConstants(ConstantsSlot::Frame, BytesOf(frame));
                device->SetTexture(0, *atlas);
                device->SetDepthTexture(1, *map);
                device->SetTexture(2, *atlas);  // the environment's slot: the shader declares it, so a draw that leaves it unbound is dropped
                device->SetTexture(3, *atlas);  // the ambient occlusion's, the same
                device->SetVertexBuffer(quad->GetVertexBuffer());
                device->SetIndexBuffer(quad->GetIndexBuffer(), Mesh::GetIndexType());
                device->SetFrameInstances(instances, 0);
                device->DrawIndexedInstanced(quad->IndexCount(), 0, 0, 1);
                device->EndPass();
            });

            const uint32_t left = 24;
            const uint32_t right = 40;
            ExpectPixel(image, round % 2 == 0 ? left : right, 18, dark);
            ExpectPixel(image, round % 2 == 0 ? right : left, 30, dark);
            ExpectPixel(image, round % 2 == 0 ? right : left, 18, lit);
            ExpectPixel(image, round % 2 == 0 ? left : right, 30, lit);
            // Outside the map, and inside the quarter of the atlas still
            ExpectPixel(image, 12, 8, lit);
        }
        backend.WaitIdle();
    }

    /// The pipeline description @p desc of a `Painter` with the UV taken once per instance
    inline PipelineDesc WithUvPerInstance(PipelineDesc desc) {
        desc.vertexLayout = {};
        desc.vertexLayout.stride = sizeof(Vertex3D);
        desc.vertexLayout.AddAttribute(kVertex3DPositionLocation, VertexFormat::Float3, offsetof(Vertex3D, position));
        desc.vertexLayout.AddAttribute(kVertex3DNormalLocation, VertexFormat::Float3, offsetof(Vertex3D, normal));
        desc.instanceLayout.stride = sizeof(Vec2);
        desc.instanceLayout.AddAttribute(kVertex3DUvLocation, VertexFormat::Float2, 0);
        return desc;
    }

    /// Instanced draws on a real device. A block is added before the passes of its frame and before one that makes the device grow its memory, and
    /// is drawn from two passes. The counters take an instanced draw for one submission with a primitive per instance, and the instance bytes for
    /// one upload. There is no block outside a frame, a block of the frame before is not drawn, and a steady frame makes no memory.
    /// @p capacity: the bytes behind the frame memory of the device
    inline void ExpectInstancedDrawsToCountOneSubmissionAndKeepTheirBlocks(IRenderer& backend, uint32_t framesInFlight, FunctionRef<uint64_t()> capacity) {
        const Painter painter(backend, false);
        ASSERT_TRUE(painter.device);
        IGpuDevice& device = *painter.device;

        const std::expected<IntrusivePtr<IGpuPipeline>, String> pipeline = device.CreatePipeline(WithUvPerInstance(painter.pipeline->GetDesc()));
        ASSERT_TRUE(pipeline.has_value()) << pipeline.error().c_str();
        const IntrusivePtr<Mesh> quad = painter.Quad(-1.0f, -1.0f, 1.0f, 1.0f);

        const Vector<Vec2> few(3, Vec2{});
        // Past the first memory of both devices
        const Vector<Vec2> many(200000, Vec2{});
        constexpr uint32_t kOfMany = 5;

        const auto beginPass = [&]() {
            device.BeginPass(PassDesc{});
            device.SetPipeline(**pipeline);
            device.SetTexture(0, *painter.white);
            device.SetConstants(ConstantsSlot::Frame, BytesOf(painter.frame));
            device.SetConstants(ConstantsSlot::Draw, BytesOf(GpuSingleDraw::SingleDrawConstants{Mat4::Identity(), ColorToLinear(kOrange)}));
            device.SetVertexBuffer(quad->GetVertexBuffer());
            device.SetIndexBuffer(quad->GetIndexBuffer(), Mesh::GetIndexType());
        };

        EXPECT_TRUE(device.AddFrameInstances(BytesOfAll(few), sizeof(Vec2)).Empty()) << "no block before a frame";

        GpuFrameInstances previous;
        uint64_t warmedUp = 0;
        for (uint32_t frame = 0; frame < framesInFlight * 3; ++frame) {
            SCOPED_TRACE(::testing::Message() << "frame " << frame);
            backend.BeginFrame(kBackground);
            backend.TakeRenderCounters();

            const GpuFrameInstances small = device.AddFrameInstances(BytesOfAll(few), sizeof(Vec2));
            const GpuFrameInstances big = device.AddFrameInstances(BytesOfAll(many), sizeof(Vec2));
            ASSERT_EQ(small.count, few.size());
            ASSERT_EQ(big.count, many.size());

            beginPass();
            device.SetFrameInstances(small, 1);
            device.DrawIndexedInstanced(quad->IndexCount(), 0, 0, 2);
            device.SetFrameInstances(big, big.count - kOfMany);
            device.DrawIndexedInstanced(quad->IndexCount(), 0, 0, kOfMany);
            device.EndPass();
            beginPass();
            device.SetFrameInstances(small, 0);
            device.DrawIndexedInstanced(quad->IndexCount(), 0, 0, small.count);
            device.EndPass();
            if (!previous.Empty()) {
                beginPass();
                device.SetFrameInstances(previous, 0);
                device.DrawIndexedInstanced(quad->IndexCount(), 0, 0, 1);  // dropped: nothing is bound
                device.EndPass();
            }
            previous = small;

            const RenderCounters counters = backend.TakeRenderCounters();
            const uint64_t instances = 2 + kOfMany + few.size();
            EXPECT_EQ(counters.drawCalls, 3u);
            EXPECT_EQ(counters.primitives, instances);
            EXPECT_EQ(counters.triangles, instances * (quad->IndexCount() / 3));
            EXPECT_EQ(counters.geometryUploadBytes, (few.size() + many.size()) * sizeof(Vec2));

            backend.EndFrame();
            backend.Present();
            if (frame + 1 == framesInFlight * 2) {
                warmedUp = capacity();
            }
        }
        EXPECT_EQ(capacity(), warmedUp) << "a steady frame makes no memory";
        // The white texture is destroyed here, which a GPU still drawing with it does not allow
        backend.WaitIdle();
    }

}  // namespace BECore::Tests::GpuPass
