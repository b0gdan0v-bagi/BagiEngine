#pragma once

// The pass cases of IGpuDevice that need no 2D draw: depth shared between passes, indices, blend modes, viewport and scissor, broken calls.
// The tests of the GPU backends call them, so they expect the same pixels of each: every case takes a started backend with a back buffer of
// GpuPass::kWidth x kHeight.

#include <BECore/Math/Color.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Common/FrameCapture.h>
#include <Common/GpuQuads.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <gtest/gtest.h>

namespace BECore::Tests::GpuPass {

    inline constexpr uint32_t kWidth = 64;
    inline constexpr uint32_t kHeight = 48;
    // Of the render targets of a case: another size than the back buffer's
    inline constexpr uint32_t kTargetWidth = 48;
    inline constexpr uint32_t kTargetHeight = 32;
    inline constexpr uint32_t kQuadIndexCount = 6;

    inline const Color kBackground{40, 90, 200, 255};
    inline const Color kOrange{220, 120, 30, 255};
    inline const Color kGreen{20, 200, 60, 255};
    inline const Color kPurple{150, 40, 180, 255};
    inline const Color kYellow{240, 220, 20, 255};
    inline const Color kGrey{90, 90, 90, 255};

    /// Draws flat colours through the device: no camera (positions are clip space) and a white ambient light only, so a pixel shows the tint
    struct Painter {
        explicit Painter(IRenderer& backend, bool withDepth = true, BlendMode blend = BlendMode::Alpha) : device(backend.GetGpuDevice()) {
            if (!device) {
                ADD_FAILURE() << "the backend has no GPU device";
                return;
            }
            PipelineDesc desc = Renderer3D::MakeLitPipelineDesc();
            desc.blend = blend;
            if (!withDepth) {
                desc.depthTest = false;
                desc.depthWrite = false;
                desc.depthFormat = DepthFormat::None;
            }
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device->CreatePipeline(desc);
            EXPECT_TRUE(made.has_value()) << made.error().c_str();
            if (made) {
                pipeline = std::move(*made);
            }
            const Array<uint8_t, kPixelChannels> pixel{255, 255, 255, 255};
            white = backend.CreateTexture(pixel.data(), 1, 1);

            frame.viewProjection = Mat4::Identity();
            frame.lightDirection = Vec4(0.0f, 0.0f, 1.0f, 0.0f);
            frame.lightColor = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
            frame.ambientColor = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
        }

        IntrusivePtr<Mesh> Quad(float left, float bottom, float right, float top, float depth = 0.5f) const {
            return Mesh::Create(*device, QuadData(left, bottom, right, top, depth));
        }

        /// Everything a draw needs but its buffers, inside a pass
        void Bind(const Color& color) const {
            device->SetPipeline(*pipeline);
            device->SetTexture(0, *white);
            const DrawConstants draw{Mat4::Identity(), ColorToLinear(color)};
            device->SetConstants(ConstantsSlot::Frame, BytesOf(frame));
            device->SetConstants(ConstantsSlot::Draw, BytesOf(draw));
        }

        void Draw(const Mesh& mesh, const Color& color) const {
            Bind(color);
            device->SetVertexBuffer(mesh.GetVertexBuffer());
            device->SetIndexBuffer(mesh.GetIndexBuffer(), Mesh::GetIndexType());
            device->DrawIndexed(mesh.IndexCount(), 0, 0);
        }

        /// A pass of one quad
        void Paint(const PassDesc& pass, const Mesh& mesh, const Color& color) const {
            device->BeginPass(pass);
            Draw(mesh, color);
            device->EndPass();
        }

        IGpuDevice* device = nullptr;
        IntrusivePtr<IGpuPipeline> pipeline;
        IntrusivePtr<ITexture> white;
        FrameConstants frame;
    };

    /// A pass that keeps the colour, with the depth attachment @p depth loaded as @p depthLoadOp says
    inline PassDesc LoadingPass(IGpuDepthTexture* depth, PassLoadOp depthLoadOp = PassLoadOp::Clear) {
        PassDesc pass;
        pass.colorLoadOp = PassLoadOp::Load;
        if (depth != nullptr) {
            pass.depth = PassDepth{depth, depthLoadOp, 1.0f};
        }
        return pass;
    }

    /// A cube in front of the default camera that shows its tint, wide enough to hold the middle of the output and no more
    struct TintedCube {
        TintedCube(IGpuDevice& device, const Color& tint) : mesh(Mesh::Create(device, MakeUnitCube())) {
            scene.light.intensity = 0.0f;
            scene.ambient.intensity = 1.0f;
            scene.instances.push_back(MeshInstance{mesh.Get(), Material{{}, tint}, Mat4::Scale(Vec3{2.0f, 2.0f, 2.0f})});
        }

        void Render(IRenderer& backend, Renderer3D& renderer3D) const {
            PassDesc pass;
            pass.colorLoadOp = PassLoadOp::Load;
            const std::expected<void, String> drawn = renderer3D.Render(backend, scene, pass);
            EXPECT_TRUE(drawn.has_value()) << drawn.error().c_str();
        }

        IntrusivePtr<Mesh> mesh;
        Scene3D scene;
    };

    /// A colour added to or multiplied with another in linear light, as an sRGB value again, worked out apart from the engine's encoding
    inline uint8_t Encode(float linear) {
        const float clamped = std::clamp(linear, 0.0f, 1.0f);
        const float srgb = clamped <= 0.0031308f ? clamped * 12.92f : 1.055f * std::pow(clamped, 1.0f / 2.4f) - 0.055f;
        return static_cast<uint8_t>(std::lround(srgb * 255.0f));
    }

    inline void ExpectPassesThatShareADepthTextureToHideWhatIsBehind(IRenderer& backend) {
        const Painter painter(backend);
        ASSERT_TRUE(painter.device);
        const IntrusivePtr<IGpuDepthTexture> depth = painter.device->CreateDepthTexture(kWidth, kHeight);
        const IntrusivePtr<Mesh> nearLeft = painter.Quad(-1.0f, -1.0f, 0.0f, 1.0f, 0.3f);
        const IntrusivePtr<Mesh> farWhole = painter.Quad(-1.0f, -1.0f, 1.0f, 1.0f, 0.7f);
        const IntrusivePtr<Mesh> fartherMiddle = painter.Quad(-0.25f, -0.25f, 0.25f, 0.25f, 0.9f);
        const IntrusivePtr<Mesh> farthestWhole = painter.Quad(-1.0f, -1.0f, 1.0f, 1.0f, 0.95f);

        const PixelBuffer first = CaptureFrame(backend, kBackground, [&] {
            // Nothing has written the depth texture, so this load clears it
            painter.Paint(LoadingPass(depth.Get(), PassLoadOp::Load), *nearLeft, kGreen);
            painter.Paint(LoadingPass(depth.Get(), PassLoadOp::Load), *farWhole, kOrange);
            // A cleared depth forgets what is in front
            painter.Paint(LoadingPass(depth.Get()), *fartherMiddle, kPurple);
        });
        ExpectPixel(first, 16, 40, kGreen);
        ExpectPixel(first, 56, 40, kOrange);
        ExpectPixel(first, 32, 24, kPurple);

        // The next frame loads what the last pass left: the middle holds a nearer depth than the quad drawn now
        const PixelBuffer second = CaptureFrame(backend, kBackground, [&] { painter.Paint(LoadingPass(depth.Get(), PassLoadOp::Load), *farthestWhole, kGrey); });
        ExpectPixel(second, 32, 24, kBackground);
        ExpectPixel(second, 56, 40, kGrey);
    }

    inline void ExpectADepthOnlyPassToWriteTheDepthThatAColorPassLoads(IRenderer& backend, uint32_t framesInFlight) {
        const Painter painter(backend);
        ASSERT_TRUE(painter.device);
        const DepthPainter depthPainter(*painter.device);
        const IntrusivePtr<IGpuDepthTexture> depth = painter.device->CreateDepthTexture(kWidth, kHeight);
        // Off centre both ways, so a flipped axis shows
        const IntrusivePtr<Mesh> topLeft = painter.Quad(-1.0f, 0.0f, 0.0f, 1.0f, 0.3f);
        const IntrusivePtr<Mesh> bottomRight = painter.Quad(0.0f, -1.0f, 1.0f, 0.0f, 0.3f);
        const IntrusivePtr<Mesh> behind = painter.Quad(-1.0f, -1.0f, 1.0f, 1.0f, 0.7f);

        for (uint32_t frame = 0; frame <= framesInFlight; ++frame) {
            SCOPED_TRACE(::testing::Message() << "frame " << frame);
            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                // The first thing of the frame: the back buffer is still unwritten, so the load below clears it to the colour of the frame
                depthPainter.Paint(*depth, *topLeft);
                depthPainter.Paint(*depth, *bottomRight, PassLoadOp::Load);
                painter.Paint(LoadingPass(depth.Get(), PassLoadOp::Load), *behind, kOrange);
            });
            ExpectPixel(image, 16, 12, kBackground);
            ExpectPixel(image, 48, 36, kBackground);
            ExpectPixel(image, 48, 12, kOrange);
            ExpectPixel(image, 16, 36, kOrange);
        }
    }

    inline void ExpectShortIndicesToReadFromTheFirstIndexWithTheVertexOffsetAdded(IRenderer& backend) {
        const Painter painter(backend);
        ASSERT_TRUE(painter.device);
        const MeshData left = QuadData(-1.0f, -1.0f, 0.0f, 1.0f, 0.5f);
        const MeshData right = QuadData(0.0f, -1.0f, 1.0f, 1.0f, 0.5f);
        Vector<Vertex3D> vertices = left.vertices;
        vertices.insert(vertices.end(), right.vertices.begin(), right.vertices.end());
        const Array<uint16_t, kQuadIndexCount> indices{0, 1, 2, 0, 2, 3};
        const Span<const std::byte> vertexBytes{reinterpret_cast<const std::byte*>(vertices.data()), vertices.size() * sizeof(Vertex3D)};
        const IntrusivePtr<IGpuBuffer> vertexBuffer = painter.device->CreateBuffer({BufferUsage::Vertex, static_cast<uint32_t>(vertexBytes.size()), {}}, vertexBytes);
        const IntrusivePtr<IGpuBuffer> indexBuffer = painter.device->CreateBuffer({BufferUsage::Index, sizeof(indices), {}}, BytesOf(indices));
        ASSERT_TRUE(vertexBuffer && indexBuffer);
        const IntrusivePtr<IGpuDepthTexture> depth = painter.device->CreateDepthTexture(kWidth, kHeight);

        const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
            painter.device->BeginPass(LoadingPass(depth.Get()));
            painter.Bind(kOrange);
            painter.device->SetVertexBuffer(*vertexBuffer);
            painter.device->SetIndexBuffer(*indexBuffer, IndexType::Uint16);
            // The four vertices of the right quad
            painter.device->DrawIndexed(kQuadIndexCount, 0, 4);
            // The second triangle alone, the upper left half of the left quad; the bound pipeline keeps the Frame block
            const DrawConstants green{Mat4::Identity(), ColorToLinear(kGreen)};
            painter.device->SetConstants(ConstantsSlot::Draw, BytesOf(green));
            painter.device->DrawIndexed(3, 3, 0);
            painter.device->EndPass();
        });
        ExpectPixel(image, 48, 12, kOrange);
        ExpectPixel(image, 48, 36, kOrange);
        ExpectPixel(image, 6, 8, kGreen);
        ExpectPixel(image, 26, 40, kBackground);
    }

    inline void ExpectAnAddAndAMultiplyPipelineToCombineInLinearLight(IRenderer& backend) {
        const Painter add(backend, false, BlendMode::Add);
        const Painter multiply(backend, false, BlendMode::Multiply);
        ASSERT_TRUE(add.device);
        const IntrusivePtr<Mesh> left = add.Quad(-1.0f, -1.0f, 0.0f, 1.0f);
        const IntrusivePtr<Mesh> right = add.Quad(0.0f, -1.0f, 1.0f, 1.0f);
        const Color added{150, 60, 0, 255};
        const Color factor{255, 128, 0, 255};

        const PixelBuffer image = CaptureFrame(backend, kGrey, [&] {
            add.Paint(LoadingPass(nullptr), *left, added);
            multiply.Paint(LoadingPass(nullptr), *right, factor);
        });
        const float grey = SrgbToLinear(kGrey.r);
        ExpectPixel(image, 16, 24, Color{Encode(grey + SrgbToLinear(added.r)), Encode(grey + SrgbToLinear(added.g)), kGrey.b, 255});
        ExpectPixel(image, 48, 24, Color{kGrey.r, Encode(grey * SrgbToLinear(factor.g)), 0, 255});
    }

    inline void ExpectViewportAndScissorInTargetPixelsFromTheTopAndCutToTheTarget(IRenderer& backend) {
        const Painter painter(backend, false);
        ASSERT_TRUE(painter.device);
        const IntrusivePtr<Mesh> whole = painter.Quad(-1.0f, -1.0f, 1.0f, 1.0f);
        const IntrusivePtr<Mesh> upperHalf = painter.Quad(-1.0f, 0.0f, 1.0f, 1.0f);
        const Rect target{0.0f, 0.0f, kWidth, kHeight};

        const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
            painter.device->BeginPass(LoadingPass(nullptr));
            painter.device->SetScissor(Rect{8.0f, 4.0f, 16.0f, 12.0f});
            painter.Draw(*whole, kOrange);
            painter.device->SetScissor(Rect{200.0f, 200.0f, 8.0f, 8.0f});
            painter.Draw(*whole, kGrey);
            painter.device->SetScissor(target);
            painter.device->SetViewport(Rect{40.0f, 28.0f, 16.0f, 12.0f});
            painter.Draw(*whole, kGreen);
            painter.device->SetViewport(Rect{-10.0f, 38.0f, 20.0f, 100.0f});
            painter.Draw(*whole, kPurple);
            painter.device->SetViewport(Rect{100.0f, 0.0f, 8.0f, 8.0f});
            painter.Draw(*whole, kGrey);
            painter.device->EndPass();
            // A new pass starts with the whole target again; Y of the clip space points up
            painter.device->BeginPass(LoadingPass(nullptr));
            painter.device->SetScissor(Rect{32.0f, 0.0f, 32.0f, 48.0f});
            painter.Draw(*upperHalf, kYellow);
            painter.device->EndPass();
        });
        ExpectPixel(image, 9, 5, kOrange);
        ExpectPixel(image, 22, 14, kOrange);
        ExpectPixel(image, 5, 5, kBackground);
        ExpectPixel(image, 26, 10, kBackground);
        ExpectPixel(image, 16, 18, kBackground);
        ExpectPixel(image, 41, 29, kGreen);
        ExpectPixel(image, 54, 38, kGreen);
        ExpectPixel(image, 36, 34, kBackground);
        ExpectPixel(image, 48, 43, kBackground);
        ExpectPixel(image, 2, 40, kPurple);
        ExpectPixel(image, 8, 46, kPurple);
        ExpectPixel(image, 13, 43, kBackground);
        ExpectPixel(image, 48, 2, kYellow);
        ExpectPixel(image, 48, 22, kYellow);
        ExpectPixel(image, 48, 26, kBackground);
        ExpectPixel(image, 28, 2, kBackground);
    }

    /// @p readTarget gives the pixels of a render target of the backend. The frame after a pass and a bound target were left open also asks for
    /// a yellow 2D rect of 8 x 8 at (40, 8) after its pass: its picture goes to @p expect2D, for a backend that draws 2D
    inline void ExpectABrokenCallToBeDroppedWithoutHarmToTheDrawsThatFollow(IRenderer& backend, FunctionRef<PixelBuffer(IRenderTarget&)> readTarget, FunctionRef<void(const PixelBuffer&)> expect2D) {
        const Painter painter(backend);
        const Painter flat(backend, false);
        ASSERT_TRUE(painter.device);
        IGpuDevice& device = *painter.device;
        const IntrusivePtr<IGpuDepthTexture> depth = device.CreateDepthTexture(kWidth, kHeight);
        const IntrusivePtr<IGpuDepthTexture> wrongSize = device.CreateDepthTexture(kWidth / 2, kHeight);
        const IntrusivePtr<Mesh> left = painter.Quad(-1.0f, -1.0f, 0.0f, 1.0f);
        const IntrusivePtr<Mesh> whole = painter.Quad(-1.0f, -1.0f, 1.0f, 1.0f, 0.1f);
        const DrawConstants draw{Mat4::Identity(), ColorToLinear(kOrange)};
        const auto everyCallOfAPass = [&] {
            device.BeginPass(LoadingPass(depth.Get()));
            painter.Draw(*whole, kGrey);
            device.EndPass();
        };

        // Between frames nothing is recorded and nothing is wrong
        everyCallOfAPass();
        const MeshData quad = QuadData(-1.0f, -1.0f, 1.0f, 1.0f, 0.1f);
        const Span<const std::byte> quadVertices{reinterpret_cast<const std::byte*>(quad.vertices.data()), quad.vertices.size() * sizeof(Vertex3D)};
        device.SetFrameGeometry(quadVertices, quad.indices);

        const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
            painter.Draw(*whole, kGrey);
            device.EndPass();
            device.BeginPass(LoadingPass(wrongSize.Get()));
            painter.Draw(*whole, kGrey);

            device.BeginPass(LoadingPass(depth.Get()));
            device.BeginPass(LoadingPass(depth.Get()));
            device.DrawIndexed(kQuadIndexCount, 0, 0);
            device.SetConstants(ConstantsSlot::Draw, BytesOf(draw));
            device.SetPipeline(*flat.pipeline);
            device.SetPipeline(*painter.pipeline);
            device.DrawIndexed(kQuadIndexCount, 0, 0);
            device.SetVertexBuffer(whole->GetIndexBuffer());
            device.SetIndexBuffer(whole->GetVertexBuffer(), IndexType::Uint32);
            device.SetVertexBuffer(whole->GetVertexBuffer());
            device.SetIndexBuffer(whole->GetIndexBuffer(), IndexType::Uint32);
            device.DrawIndexed(kQuadIndexCount, 0, 0);
            device.SetConstants(ConstantsSlot::Frame, BytesOf(draw));
            device.SetConstants(ConstantsSlot::Frame, BytesOf(painter.frame));
            device.SetConstants(ConstantsSlot::Draw, BytesOf(draw));
            device.DrawIndexed(kQuadIndexCount, 0, 0);
            device.SetTexture(kMaxTextureSlots, *painter.white);
            device.SetTexture(0, *painter.white);
            device.DrawIndexed(kQuadIndexCount, 1, 0);
            device.SetFrameGeometry({}, quad.indices);
            device.SetFrameGeometry(quadVertices, {});
            device.SetFrameGeometry(quadVertices, quad.indices);
            device.DrawIndexed(kQuadIndexCount, 1, 0);
            backend.DrawFilledRect(40.0f, 8.0f, 8.0f, 8.0f, kGrey);
            painter.Draw(*left, kGreen);
            // The pass is left open
        });
        ExpectPixel(image, 16, 24, kGreen);
        ExpectPixel(image, 44, 12, kBackground);
        ExpectPixel(image, 56, 40, kBackground);

        // The same on a bound target that is left bound
        const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kWidth, kHeight);
        ASSERT_TRUE(target);
        CaptureFrame(backend, kBackground, [&] {
            backend.Clear(kPurple);
            backend.SetRenderTarget(target.Get());
            device.BeginPass(LoadingPass(depth.Get()));
            painter.Draw(*left, kYellow);
        });
        const PixelBuffer drawn = readTarget(*target);
        ExpectPixel(drawn, 16, 24, kYellow);
        ExpectPixel(drawn, 48, 24, kPurple);

        const PixelBuffer after = CaptureFrame(backend, kBackground, [&] {
            painter.Paint(LoadingPass(depth.Get()), *left, kOrange);
            backend.DrawFilledRect(40.0f, 8.0f, 8.0f, 8.0f, kYellow);
        });
        ExpectPixel(after, 16, 24, kOrange);
        expect2D(after);

        // A depth-only pass takes no colour pipeline, and a colour pass no depth-only one
        const DepthPainter depthPainter(device);
        const PixelBuffer mixed = CaptureFrame(backend, kBackground, [&] {
            PassDesc depthOnly;
            depthOnly.colorAttachment = false;
            depthOnly.depth = PassDepth{depth.Get(), PassLoadOp::Clear, 1.0f};
            device.BeginPass(depthOnly);
            painter.Draw(*whole, kGrey);
            device.EndPass();
            device.BeginPass(LoadingPass(depth.Get()));
            device.SetPipeline(*depthPainter.pipeline);
            device.DrawIndexed(kQuadIndexCount, 0, 0);
            painter.Draw(*left, kGreen);
            device.EndPass();
        });
        ExpectPixel(mixed, 16, 24, kGreen);
        ExpectPixel(mixed, 48, 24, kBackground);
    }

    /// A quad as frame geometry, its four vertices behind @p unusedVertices others and its six indices behind @p unusedIndices that draw nothing:
    /// a set that is only drawn right when all of it reached the GPU
    struct FrameQuad {
        FrameQuad(float left, float bottom, float right, float top, uint32_t unusedVertices = 0, uint32_t unusedIndices = 0) {
            const MeshData quad = QuadData(left, bottom, right, top, 0.5f);
            vertices.resize(unusedVertices);
            vertices.insert(vertices.end(), quad.vertices.begin(), quad.vertices.end());
            indices.resize(unusedIndices, 0u);
            for (const uint32_t index : quad.indices) {
                indices.push_back(unusedVertices + index);
            }
        }

        void Draw(IGpuDevice& device) const {
            device.SetFrameGeometry({reinterpret_cast<const std::byte*>(vertices.data()), vertices.size() * sizeof(Vertex3D)}, indices);
            device.DrawIndexed(static_cast<uint32_t>(indices.size()), 0, 0);
        }

        [[nodiscard]] uint64_t Bytes() const {
            return vertices.size() * sizeof(Vertex3D) + indices.size() * sizeof(uint32_t);
        }

        Vector<Vertex3D> vertices;
        Vector<uint32_t> indices;
    };

    /// Every set of frame geometry of a pass keeps its own vertices and indices: a small one, one past the first memory of a device and a small
    /// one again. The frames, more than are in flight, draw into a target each and none is waited for, so a set written over by a later frame
    /// shows; their geometry alternates between two mirrored layouts. @p readTarget as above, @p capacity the bytes behind SetFrameGeometry()
    inline void ExpectEverySetOfFrameGeometryToBeDrawnAsItWasHanded(IRenderer& backend, uint32_t framesInFlight, FunctionRef<PixelBuffer(IRenderTarget&)> readTarget,
                                                                    FunctionRef<uint64_t()> capacity) {
        const Painter painter(backend, false);
        ASSERT_TRUE(painter.device);
        IGpuDevice& device = *painter.device;
        // About 1.3 MB of vertices and 1.2 MB of indices; the last frame asks for several times that again
        constexpr uint32_t kUnusedVertices = 40000;
        constexpr uint32_t kUnusedIndices = 300000;
        constexpr uint32_t kLastGrowth = 4;
        const uint32_t steadyFrames = framesInFlight * 3;
        const Array<Color, 3> colors{kOrange, kGreen, kPurple};
        Vector<IntrusivePtr<IRenderTarget>> targets;
        uint64_t warmedUp = 0;

        for (uint32_t frame = 0; frame <= steadyFrames; ++frame) {
            const bool last = frame == steadyFrames;
            const float side = frame % 2 == 0 ? 1.0f : -1.0f;  // the big quad on the right, or mirrored on the left
            const uint32_t growth = last ? kLastGrowth : 1;
            const FrameQuad upper(std::min(-side, 0.0f), 0.0f, std::max(-side, 0.0f), 1.0f);
            const FrameQuad big(std::min(side, 0.0f), -1.0f, std::max(side, 0.0f), 1.0f, kUnusedVertices * growth, kUnusedIndices * growth);
            const FrameQuad lower(std::min(-side, 0.0f), -1.0f, std::max(-side, 0.0f), 0.0f);
            targets.push_back(backend.CreateRenderTarget(kWidth, kHeight));
            ASSERT_TRUE(targets.back());

            backend.BeginFrame(kBackground);
            backend.TakeRenderCounters();
            PassDesc pass;
            pass.target = targets.back().Get();
            pass.clearColor = kBackground;
            device.BeginPass(pass);
            painter.Bind(colors[frame % 3]);
            upper.Draw(device);
            const DrawConstants second{Mat4::Identity(), ColorToLinear(colors[(frame + 1) % 3])};
            device.SetConstants(ConstantsSlot::Draw, BytesOf(second));
            big.Draw(device);
            const DrawConstants third{Mat4::Identity(), ColorToLinear(colors[(frame + 2) % 3])};
            device.SetConstants(ConstantsSlot::Draw, BytesOf(third));
            lower.Draw(device);
            device.EndPass();
            EXPECT_EQ(backend.TakeRenderCounters().geometryUploadBytes, upper.Bytes() + big.Bytes() + lower.Bytes());
            backend.EndFrame();
            backend.Present();

            if (frame + 1 == framesInFlight * 2) {
                warmedUp = capacity();
            }
            if (frame + 1 == steadyFrames) {
                EXPECT_EQ(capacity(), warmedUp) << "a steady frame makes no memory";
            }
        }
        EXPECT_GT(capacity(), warmedUp);

        for (uint32_t frame = 0; frame <= steadyFrames; ++frame) {
            SCOPED_TRACE(::testing::Message() << "frame " << frame);
            const PixelBuffer image = readTarget(*targets[frame]);
            const bool mirrored = frame % 2 != 0;
            const uint32_t small = mirrored ? 48 : 16;
            ExpectPixel(image, small, 12, colors[frame % 3]);
            ExpectPixel(image, mirrored ? 16 : 48, 24, colors[(frame + 1) % 3]);
            ExpectPixel(image, small, 36, colors[(frame + 2) % 3]);
        }
    }

}  // namespace BECore::Tests::GpuPass
