#pragma once

#include <BECore/Renderer/TextureSampling.h>
#include <BECore/Types/Containers.h>
#include <vulkan/vulkan.h>

namespace BECore {

    class VulkanTexture;

    /**
     * What the textures of the backend are bound with: the descriptor set layout of one combined image sampler (binding 0), the samplers
     * of the textures and the pools their sets come from. The pipelines are the GPU device's (Gpu/), which takes this layout for a texture
     * slot, so the set of a texture binds as it is.
     */
    class VulkanTexturePipeline {
    public:
        VulkanTexturePipeline() = default;
        ~VulkanTexturePipeline() = default;

        VulkanTexturePipeline(const VulkanTexturePipeline&) = delete;
        VulkanTexturePipeline& operator=(const VulkanTexturePipeline&) = delete;

        /// A set and the pool it came from: a pool cannot be found from the set, and the set is freed to its own pool.
        struct DescriptorAllocation {
            VkDescriptorSet set = VK_NULL_HANDLE;
            VkDescriptorPool pool = VK_NULL_HANDLE;
        };

        /// How many sets one pool holds; another pool is made only when none has room (AllocateDescriptorSet).
        static constexpr uint32_t kSetsPerPool = 512;

        bool Initialize(VkDevice device);

        /// Destroys the pools and the samplers, first the Vulkan objects of the textures still alive (Adopt()). The GPU must be idle.
        void Destroy(VkDevice device);

        /// A texture with a set of these pools, until it is forgotten or Destroy() takes its objects
        void Adopt(VulkanTexture& texture) {
            _textures.push_back(&texture);
        }
        void Forget(VulkanTexture& texture);

        /// The sampler of the textures that reads as @p sampling says (its level 1 to what the device allows), made at its first use and alive
        /// until Destroy(); null (logged) when it cannot be made
        [[nodiscard]] VkSampler FindSampler(VkDevice device, const TextureSampling& sampling);

        /// Allocates and writes a set that samples @p imageView with the sampler of the default sampling. The pools have
        /// VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT so the owner frees the set alone (VulkanTexture destructor).
        /// Room that sets freed from any pool left is used before a pool is made; an empty result (set is null) means the allocation
        /// failed and is logged.
        DescriptorAllocation AllocateDescriptorSet(VkDevice device, VkImageView imageView);

        /// The same with what @p image says: a sampler of the caller's, alive as long as the set, and the layout the image is sampled in
        DescriptorAllocation AllocateDescriptorSet(VkDevice device, const VkDescriptorImageInfo& image);

        VkDescriptorSetLayout GetDescriptorSetLayout() const {
            return _descriptorSetLayout;
        }

        [[nodiscard]] size_t GetPoolCount() const {
            return _descriptorPools.size();
        }

    private:
        VkDescriptorPool CreateDescriptorPool(VkDevice device);

        VkDescriptorSetLayout _descriptorSetLayout = VK_NULL_HANDLE;
        // The last one is allocated from first. The owners free their sets straight to a pool, so which of the others has room is
        // only found by asking it
        Vector<VkDescriptorPool> _descriptorPools;
        Vector<VulkanTexture*> _textures;
        // By TextureSamplingIndex(); the first, of the default sampling, is made at Initialize()
        Array<VkSampler, kTextureSamplingCount> _samplers{};
    };

}  // namespace BECore
