#include <Common/GpuInstancingCases.h>
#include <CoreSdlGpu/SdlGpuDevice.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    TEST(SdlGpuInstancingTest, InstancedDrawsCountOneSubmissionAndKeepTheirBlocks) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) {
            GpuPass::ExpectInstancedDrawsToCountOneSubmissionAndKeepTheirBlocks(backend, SdlGpuRendererBackend::kMaxFramesInFlight,
                                                                                [&backend] { return static_cast<SdlGpuDevice&>(*backend.GetGpuDevice()).GetFrameGeometryCapacity(); });
        });
    }

    TEST(SdlGpuInstancingTest, InstancesHaveTheirOwnPlaceTintAndPartOfTheAtlas) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) {
            GpuPass::ExpectInstancesToHaveTheirOwnPlaceTintAndPartOfTheAtlas(backend, SdlGpuRendererBackend::kMaxFramesInFlight);
        });
    }

    TEST(SdlGpuInstancingTest, AnInstancedDrawHasItsVertexBufferThoughTheCallerReleasedIt) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) {
            const GpuPass::Painter painter(backend, false);
            ASSERT_TRUE(painter.device);
            IGpuDevice& device = *painter.device;
            const std::expected<IntrusivePtr<IGpuPipeline>, String> pipeline = device.CreatePipeline(GpuPass::WithUvPerInstance(painter.pipeline->GetDesc()));
            ASSERT_TRUE(pipeline.has_value()) << pipeline.error().c_str();
            IntrusivePtr<Mesh> quad = painter.Quad(-1.0f, -1.0f, 0.0f, 1.0f);
            IntrusivePtr<Mesh> later;
            const Vector<Vec2> uvs(1, Vec2{});

            const PixelBuffer image = CaptureFrame(backend, GpuPass::kBackground, [&] {
                const GpuFrameInstances instances = device.AddFrameInstances(GpuPass::BytesOfAll(uvs), sizeof(Vec2));
                device.BeginPass(GpuPass::LoadingPass(nullptr));
                device.SetPipeline(**pipeline);
                device.SetTexture(0, *painter.white);
                device.SetConstants(ConstantsSlot::Frame, BytesOf(painter.frame));
                device.SetConstants(ConstantsSlot::Draw, BytesOf(DrawConstants{Mat4::Identity(), ColorToLinear(GpuPass::kOrange)}));
                device.SetVertexBuffer(quad->GetVertexBuffer());
                device.SetIndexBuffer(quad->GetIndexBuffer(), Mesh::GetIndexType());
                device.SetFrameInstances(instances, 0);
                quad = {};
                // A buffer made now may get the memory of a released one, and the draw would show the other half
                later = painter.Quad(0.0f, -1.0f, 1.0f, 1.0f);
                device.DrawIndexedInstanced(later->IndexCount(), 0, 0, 1);
                device.EndPass();
            });

            ExpectPixel(image, GpuPass::kWidth / 4, GpuPass::kHeight / 2, GpuPass::kOrange);
            ExpectPixel(image, GpuPass::kWidth * 3 / 4, GpuPass::kHeight / 2, GpuPass::kBackground);
            backend.WaitIdle();
        });
    }

    TEST(SdlGpuInstancingTest, AnInstanceBufferDrawsFromAnyFirstInstanceInAnyFrame) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) {
            GpuPass::ExpectAnInstanceBufferToDrawFromAnyFirstInstanceInAnyFrame(backend, SdlGpuRendererBackend::kMaxFramesInFlight);
        });
    }

    TEST(SdlGpuInstancingTest, AnInstancedDepthPassShadowsWhatTheSameBlockDraws) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) {
            GpuPass::ExpectAnInstancedDepthPassToShadowWhatTheSameBlockDraws(backend, SdlGpuRendererBackend::kMaxFramesInFlight);
        });
    }

}  // namespace BECore::Tests
