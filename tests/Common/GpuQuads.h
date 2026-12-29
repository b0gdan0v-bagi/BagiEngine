#pragma once

// What a test that builds its own passes on an IGpuDevice draws with

#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Types/Types.h>
#include <Common/GpuSingleDraw.h>
#include <cstddef>
#include <expected>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// An axis-aligned quad in clip space (Y up), at the depth @p depth
    inline MeshData QuadData(float left, float bottom, float right, float top, float depth) {
        MeshData data;
        const Vec3 normal{0.0f, 0.0f, 1.0f};
        data.vertices = {Vertex3D{{left, bottom, depth}, normal, {0.0f, 1.0f}}, Vertex3D{{right, bottom, depth}, normal, {1.0f, 1.0f}}, Vertex3D{{right, top, depth}, normal, {1.0f, 0.0f}},
                         Vertex3D{{left, top, depth}, normal, {0.0f, 0.0f}}};
        data.indices = {0, 1, 2, 0, 2, 3};
        return data;
    }

    template <typename T>
    Span<const std::byte> BytesOf(const T& value) {
        return {reinterpret_cast<const std::byte*>(&value), sizeof(T)};
    }

    /// Writes quads into a depth texture in depth-only passes, their positions taken as the clip space of the light
    struct DepthPainter {
        explicit DepthPainter(IGpuDevice& gpu) : device(gpu) {
            std::expected<IntrusivePtr<IGpuPipeline>, String> made = device.CreatePipeline(GpuSingleDraw::MakeSingleShadowDepthPipelineDesc());
            EXPECT_TRUE(made.has_value()) << made.error().c_str();
            if (made) {
                pipeline = std::move(*made);
            }
        }

        /// A pass of one quad
        void Paint(IGpuDepthTexture& depth, const Mesh& mesh, PassLoadOp loadOp = PassLoadOp::Clear) const {
            PassDesc pass;
            pass.colorAttachment = false;
            pass.depth = PassDepth{&depth, loadOp, 1.0f};
            device.BeginPass(pass);
            device.SetPipeline(*pipeline);
            const ShadowPassConstants frame{Mat4::Identity()};
            const GpuSingleDraw::SingleDrawConstants draw{Mat4::Identity(), Vec4{}};
            device.SetConstants(ConstantsSlot::Frame, BytesOf(frame));
            device.SetConstants(ConstantsSlot::Draw, BytesOf(draw));
            device.SetVertexBuffer(mesh.GetVertexBuffer());
            device.SetIndexBuffer(mesh.GetIndexBuffer(), Mesh::GetIndexType());
            device.DrawIndexed(mesh.IndexCount(), 0, 0);
            device.EndPass();
        }

        IGpuDevice& device;
        IntrusivePtr<IGpuPipeline> pipeline;
    };

}  // namespace BECore::Tests
