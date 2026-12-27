#pragma once

#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/TextureSampling.h>
#include <BECore/Types/Containers.h>
#include <CoreVulkan/Gpu/VulkanRetireQueue.h>
#include <CoreVulkan/VulkanTexturePipeline.h>
#include <cstdint>
#include <vulkan/vulkan.h>

namespace BECore {

    /**
     * Vulkan implementation of ITexture.
     * Image, view and descriptor sets of one texture. The last reference may be released at any point of a frame: the destructor
     * hands them to the backend's retire queue (VulkanOwnedHandles), since a frame may still read them. The samplers are the
     * texture pipeline's. A texture may outlive the backend: the queue's Destroy() takes its Vulkan objects, and it has no
     * descriptor set from then on.
     */
    class VulkanTexture : public ITexture {
        BE_CLASS(VulkanTexture)
    public:
        VulkanTexture() = default;
        ~VulkanTexture() override = default;

        ResourceState GetState() const override;
        PoolString GetPath() const override;
        uint64_t GetMemoryUsage() const override;
        PoolString GetTypeName() const override;

        float GetWidth() const override;
        float GetHeight() const override;
        uint32_t GetMipLevelCount() const override {
            return _mipLevels;
        }

        void* GetNativeHandle() const override {
            return static_cast<void*>(GetDescriptorSet());
        }
        bool TakeContent(ITexture& fresh) override;

        VkImageView GetImageView() const {
            return _handles ? _handles->Get().imageView : VkImageView{VK_NULL_HANDLE};
        }
        /// The set of the default sampling
        VkDescriptorSet GetDescriptorSet() const {
            return _handles ? _handles->Get().descriptorSet : VkDescriptorSet{VK_NULL_HANDLE};
        }
        /// The set that reads the texture as @p sampling says (its level 1 to what the device allows), made at its first use: a set is never
        /// rewritten, a frame in flight may hold it. Where none can be made (logged, once for this sampling) it is GetDescriptorSet()
        [[nodiscard]] VkDescriptorSet FindDescriptorSet(const TextureSampling& sampling);

    private:
        friend class VulkanTextureLoader;
        friend class VulkanTextureUpload;

        /// Takes over @p handles: the image, its memory and view, and the set of the default sampling with its pool
        void SetLoaded(PoolString path, VulkanTexturePipeline& pipeline, VulkanRetireQueue& queue, VkDevice device, const VulkanGpuHandles& handles, uint32_t width, uint32_t height,
                       uint32_t mipLevels, uint64_t memoryUsage);
        void SetFailed(PoolString path);

        /// The set of a sampling that is not the default one
        struct SampledSet {
            TextureSampling sampling;
            UniquePtr<VulkanOwnedHandles> handles;  ///< the set and its pool; none: the set could not be made
        };

        // For the sets of other samplings; null before SetLoaded(), dangling once the backend is destroyed (GetDescriptorSet() is null then)
        VulkanTexturePipeline* _pipeline = nullptr;
        VulkanRetireQueue* _queue = nullptr;
        VkDevice _device = VK_NULL_HANDLE;

        // Behind pointers, since the queue keeps their addresses and TakeContent() swaps them
        UniquePtr<VulkanOwnedHandles> _handles;  // none before SetLoaded()
        Vector<SampledSet> _sampledSets;         // of the samplings it was bound with

        PoolString _path;
        ResourceState _state = ResourceState::Unloaded;
        float _width = 0.0f;
        float _height = 0.0f;
        uint32_t _mipLevels = 1;
        uint64_t _memoryUsage = 0;  // the pixels of every level
    };

}  // namespace BECore
