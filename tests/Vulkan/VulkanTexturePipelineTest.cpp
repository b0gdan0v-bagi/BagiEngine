#include <BECore/Utils/ScopeGuard.h>
#include <Common/GpuSamplingCases.h>
#include <CoreVulkan/VulkanTexture.h>
#include <CoreVulkan/VulkanTexturePipeline.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    // Textures that are loaded and released for a whole run must not grow the pools without bound
    TEST(VulkanTexturePipelineTest, RoomFreedInAnOlderPoolIsUsedBeforeAPoolIsMade) {
        constexpr uint32_t kSize = 8;
        constexpr uint32_t kFreed = 3;
        constexpr size_t kMostSets = VulkanTexturePipeline::kSetsPerPool * 8;
        ForEachOffscreenBackend(kSize, kSize, [kSize, kFreed, kMostSets](VulkanRendererBackend& backend) {
            const VkDevice device = backend.GetVkDevice();
            const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kSize, kSize);
            ASSERT_TRUE(target);
            const VkImageView view = static_cast<const VulkanRenderTarget&>(*target).GetImageView();
            VulkanTexturePipeline pipeline;
            ASSERT_TRUE(pipeline.Initialize(device));
            const ScopeGuard destroy([&pipeline, device] { pipeline.Destroy(device); });

            // Until a second pool appears. A driver may hand out more sets than a pool asked for, so how many the first one holds is
            // counted, and one that never calls a pool full has nothing to show here
            Vector<VulkanTexturePipeline::DescriptorAllocation> sets;
            while (pipeline.GetPoolCount() == 1 && sets.size() <= kMostSets) {
                sets.push_back(pipeline.AllocateDescriptorSet(device, view));
                ASSERT_NE(sets.back().set, VkDescriptorSet{VK_NULL_HANDLE});
            }
            if (pipeline.GetPoolCount() == 1) {
                return;
            }
            const size_t capacity = sets.size() - 1;
            const VkDescriptorPool older = sets.front().pool;
            for (uint32_t i = 0; i < kFreed; ++i) {
                ASSERT_EQ(vkFreeDescriptorSets(device, older, 1, &sets[i].set), VK_SUCCESS);
            }

            // What is left of the second pool, then the room freed in the first
            size_t fromOlder = 0;
            for (size_t i = 0; i < capacity - 1 + kFreed; ++i) {
                const VulkanTexturePipeline::DescriptorAllocation allocation = pipeline.AllocateDescriptorSet(device, view);
                ASSERT_NE(allocation.set, VkDescriptorSet{VK_NULL_HANDLE});
                fromOlder += allocation.pool == older ? 1 : 0;
            }
            EXPECT_EQ(fromOlder, kFreed);
            EXPECT_EQ(pipeline.GetPoolCount(), 2u);
        });
    }

    // A reload swaps the image under the sets of a texture, so a set that stayed behind would sample the old view. The validation layer also
    // tells of a sampler Destroy() forgets, here with a texture that outlives the backend
    TEST(VulkanTexturePipelineTest, TheSetsOfEverySamplingGoWithTheImageOfTheirTexture) {
        IntrusivePtr<ITexture> picture;
        ForEachOffscreenBackend(GpuSampling::kWidth, GpuSampling::kHeight, [&picture](VulkanRendererBackend& backend) {
            const GpuSampling::Painter painter(backend);
            picture = GpuSampling::MakeTexelPicture(backend);
            const Color purple{255, 0, 255, 255};
            const Array<uint8_t, kPixelChannels> pixel{purple.r, purple.g, purple.b, purple.a};
            IntrusivePtr<ITexture> fresh = backend.CreateTexture(pixel.data(), 1, 1);
            ASSERT_TRUE(painter.pipeline && picture && fresh);
            const TextureWrapping repeat{TextureWrap::Repeat, TextureWrap::Repeat};
            const auto draw = [&] {
                return CaptureFrame(backend, GpuSampling::kBackground, [&] {
                    painter.BeginPass();
                    for (const TextureSampling sampling : {TextureSampling{{TextureWrap::Mirror, TextureWrap::Mirror}}, TextureSampling{{}, 4}, TextureSampling{}, TextureSampling{repeat}}) {
                        painter.device->SetTexture(0, *picture, sampling);
                        painter.DrawTiles(0);
                    }
                    painter.device->EndPass();
                });
            };

            GpuSampling::ExpectTiles(draw(), 0, repeat);
            ASSERT_TRUE(static_cast<VulkanTexture&>(*picture).TakeContent(*fresh));
            fresh = {};  // with the old image, which no frame reads any more
            ExpectPixel(draw(), 0, 0, purple);
        });
    }

}  // namespace BECore::Tests
