#include <BECore/Renderer/BlockImage.h>
#include <BECore/Renderer/MipChain.h>
#include <Common/GpuPassCases.h>
#include <Common/GpuTargetContractCases.h>
#include <CoreVulkan/VulkanTexture.h>
#include <CoreVulkan/VulkanTextureUpload.h>
#include <Vulkan/VulkanTestSupport.h>

// The rules of the IRenderer and IGpuDevice contract that the Vulkan API would not hold by itself: a call that reached it is a
// validation error, which fails the run

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kBackSide = 16;
        constexpr uint32_t kBeyondAnyDevice = 1u << 30;

        void ExpectNoResourceOfTheSize(VulkanRendererBackend& backend, const uint8_t* rgba, uint32_t width, uint32_t height) {
            SCOPED_TRACE(::testing::Message() << width << " x " << height);
            EXPECT_FALSE(backend.CreateTexture(rgba, width, height));
            EXPECT_FALSE(backend.CreateDataTexture(rgba, width, height));
            EXPECT_FALSE(backend.CreateRenderTarget(width, height));
            EXPECT_FALSE(backend.CreateColorTarget(width, height, ColorFormat::Output));
        }

        /// The upload of the file loader, for pixels of a real @p width x 1
        ResourceState UploadOfAWidePicture(VulkanRendererBackend& backend, uint32_t width) {
            const Vector<uint8_t> rgba(size_t{width} * MipChain::kTexelBytes);
            const MipChain chain(rgba.data(), width, 1, TextureMips::None(), TexelContent::Color);
            return VulkanTextureUpload::Upload(backend, "wide"_intern, rgba.data(), chain, TexelContent::Color)->GetState();
        }

    }  // namespace

    TEST(VulkanGpuContractTest, ASideOfZeroOrOverTheDeviceLimitMakesNoTextureAndNoTarget) {
        ForEachOffscreenBackend(kBackSide, kBackSide, [](VulkanRendererBackend& backend) {
            // Real memory of the first size past the limit, so only the check keeps it from the API
            const uint32_t overTheLimit = backend.GetVulkanDevice().GetMaxImageDimension2D() + 1;
            const Vector<uint8_t> rgba(size_t{overTheLimit} * MipChain::kTexelBytes);

            ExpectNoResourceOfTheSize(backend, rgba.data(), overTheLimit, 1);
            ExpectNoResourceOfTheSize(backend, rgba.data(), 0, 1);
            ExpectNoResourceOfTheSize(backend, rgba.data(), 1, 0);
            EXPECT_FALSE(backend.CreateRenderTarget(1, kBeyondAnyDevice));
            EXPECT_FALSE(backend.CreateColorTarget(1, kBeyondAnyDevice, ColorFormat::Output));
            EXPECT_EQ(UploadOfAWidePicture(backend, overTheLimit), ResourceState::Failed);
        });
    }

    TEST(VulkanGpuContractTest, NothingIsMadeAfterDestroy) {
        ForEachOffscreenBackend(kBackSide, kBackSide, [](VulkanRendererBackend& backend) {
            backend.Destroy();
            const Array<uint8_t, MipChain::kTexelBytes> rgba{};

            ExpectNoResourceOfTheSize(backend, rgba.data(), 1, 1);
            EXPECT_EQ(UploadOfAWidePicture(backend, 1), ResourceState::Failed);
        });
    }

    TEST(VulkanGpuContractTest, ADrawUnderAScissorWithoutAPixelIsNotCounted) {
        ForEachOffscreenBackend(kBackSide, kBackSide, [](VulkanRendererBackend& backend) {
            const GpuPass::Painter painter(backend, false);
            const IntrusivePtr<Mesh> quad = painter.Quad(-1.0f, -1.0f, 1.0f, 1.0f);
            backend.BeginFrame(GpuPass::kBackground);
            backend.TakeRenderCounters();

            painter.device->BeginPass(PassDesc{});
            painter.device->SetScissor(Rect{static_cast<float>(kBackSide), 0.0f, 8.0f, 8.0f});
            painter.Draw(*quad, GpuPass::kOrange);
            EXPECT_EQ(backend.TakeRenderCounters().drawCalls, 0u);
            painter.device->SetScissor(Rect{0.0f, 0.0f, 8.0f, 8.0f});
            painter.Draw(*quad, GpuPass::kOrange);
            EXPECT_EQ(backend.TakeRenderCounters().drawCalls, 1u);
            painter.device->EndPass();

            backend.EndFrame();
            backend.Present();
            backend.WaitIdle();
        });
    }

    TEST(VulkanGpuContractTest, ABlockImageWithFewerBytesThanItsLevelsNeedIsNotUploaded) {
        ForEachOffscreenBackend(kBackSide, kBackSide, [](VulkanRendererBackend& backend) {
            BlockImage cut{TextureBlockFormat::Bc7, 8, 8, 1, {}};
            cut.blocks.resize(BlockImage::kBlockBytes);

            EXPECT_EQ(VulkanTextureUpload::Upload(backend, "cut"_intern, cut)->GetState(), ResourceState::Failed);
        });
    }

    TEST(VulkanGpuContractTest, ACallWithNoLiveTargetBindsNothing) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { GpuTargetContract::ExpectACallWithNoLiveTargetToBindNothing(backend); });
    }

    TEST(VulkanGpuContractTest, ATargetOfAnotherFormatIsNeitherBoundNorCaptured) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { GpuTargetContract::ExpectATargetOfAnotherFormatToBeNeitherBoundNorCaptured(backend); });
    }

    TEST(VulkanGpuContractTest, ATargetIsBoundOverAnotherAndAfterADraw) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { GpuTargetContract::ExpectATargetToBeBoundOverAnotherAndAfterADraw(backend); });
    }

    TEST(VulkanGpuContractTest, AnEmptyCallbackDropsThePendingRequest) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { GpuTargetContract::ExpectAnEmptyCallbackToDropThePendingRequest(backend); });
    }

}  // namespace BECore::Tests
