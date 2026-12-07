#pragma once

#include <Common/GpuPassCases.h>

namespace BECore::Tests::GpuPass {

    /// Instanced draws on a real device. A block is added before the passes of its frame and before one that makes the device grow its memory, and
    /// is drawn from two passes. The counters take an instanced draw for one submission with a primitive per instance, and the instance bytes for
    /// one upload. There is no block outside a frame, a block of the frame before is not drawn, and a steady frame makes no memory.
    /// @p capacity: the bytes behind the frame memory of the device
    inline void ExpectInstancedDrawsToCountOneSubmissionAndKeepTheirBlocks(IRenderer& backend, uint32_t framesInFlight, FunctionRef<uint64_t()> capacity) {
        const Painter painter(backend, false);
        ASSERT_TRUE(painter.device);
        IGpuDevice& device = *painter.device;

        // The pipeline of the painter with the UV taken once per instance
        PipelineDesc desc = painter.pipeline->GetDesc();
        desc.vertexLayout = {};
        desc.vertexLayout.stride = sizeof(Vertex3D);
        desc.vertexLayout.AddAttribute(kVertex3DPositionLocation, VertexFormat::Float3, offsetof(Vertex3D, position));
        desc.vertexLayout.AddAttribute(kVertex3DNormalLocation, VertexFormat::Float3, offsetof(Vertex3D, normal));
        desc.instanceLayout.stride = sizeof(Vec2);
        desc.instanceLayout.AddAttribute(kVertex3DUvLocation, VertexFormat::Float2, 0);
        const std::expected<IntrusivePtr<IGpuPipeline>, String> pipeline = device.CreatePipeline(desc);
        ASSERT_TRUE(pipeline.has_value()) << pipeline.error().c_str();
        const IntrusivePtr<Mesh> quad = painter.Quad(-1.0f, -1.0f, 1.0f, 1.0f);

        const Vector<Vec2> few(3, Vec2{});
        // Past the first memory of both devices
        const Vector<Vec2> many(200000, Vec2{});
        constexpr uint32_t kOfMany = 5;
        const auto bytes = [](const Vector<Vec2>& values) { return Span<const std::byte>{reinterpret_cast<const std::byte*>(values.data()), values.size() * sizeof(Vec2)}; };

        const auto beginPass = [&]() {
            device.BeginPass(PassDesc{});
            device.SetPipeline(**pipeline);
            device.SetTexture(0, *painter.white);
            device.SetConstants(ConstantsSlot::Frame, BytesOf(painter.frame));
            device.SetConstants(ConstantsSlot::Draw, BytesOf(DrawConstants{Mat4::Identity(), ColorToLinear(kOrange)}));
            device.SetVertexBuffer(quad->GetVertexBuffer());
            device.SetIndexBuffer(quad->GetIndexBuffer(), Mesh::GetIndexType());
        };

        EXPECT_TRUE(device.AddFrameInstances(bytes(few), sizeof(Vec2)).Empty()) << "no block before a frame";

        GpuFrameInstances previous;
        uint64_t warmedUp = 0;
        for (uint32_t frame = 0; frame < framesInFlight * 3; ++frame) {
            SCOPED_TRACE(::testing::Message() << "frame " << frame);
            backend.BeginFrame(kBackground);
            backend.TakeRenderCounters();

            const GpuFrameInstances small = device.AddFrameInstances(bytes(few), sizeof(Vec2));
            const GpuFrameInstances big = device.AddFrameInstances(bytes(many), sizeof(Vec2));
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
