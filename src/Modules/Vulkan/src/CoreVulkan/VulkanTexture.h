#pragma once

#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/TextureSampling.h>
#include <BECore/Types/Containers.h>
#include <CoreVulkan/VulkanTexturePipeline.h>
#include <cstdint>
#include <vulkan/vulkan.h>

namespace BECore {

    /**
     * Vulkan implementation of ITexture.
     * Image, view and descriptor sets of one texture, all destroyed in the destructor: the GPU must be idle before the
     * last reference is released. The samplers are the texture pipeline's. A texture may outlive the backend: the
     * pipeline's Destroy() takes its Vulkan objects, and it has no descriptor set from then on.
     */
    class VulkanTexture : public ITexture {
        BE_CLASS(VulkanTexture)
    public:
        VulkanTexture() = default;
        ~VulkanTexture() override;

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
            return static_cast<void*>(_descriptorSet);
        }
        bool TakeContent(ITexture& fresh) override;

        VkImageView GetImageView() const {
            return _imageView;
        }
        /// The set of the default sampling
        VkDescriptorSet GetDescriptorSet() const {
            return _descriptorSet;
        }
        /// The set that reads the texture as @p sampling says (its level 1 to what the device allows), made at its first use: a set is never
        /// rewritten, a frame in flight may hold it. Where none can be made (logged, once for this sampling) it is GetDescriptorSet()
        [[nodiscard]] VkDescriptorSet FindDescriptorSet(const TextureSampling& sampling);

    private:
        friend class VulkanTexturePipeline;
        friend class VulkanTextureLoader;
        friend class VulkanTextureUpload;

        void SetLoaded(PoolString path, VulkanTexturePipeline& pipeline, VkDevice device, VkDescriptorPool descriptorPool, VkImage image, VkDeviceMemory memory, VkImageView imageView,
                       VkDescriptorSet descriptorSet, uint32_t width, uint32_t height, uint32_t mipLevels, uint64_t memoryUsage);
        void SetFailed(PoolString path);
        void DestroyGpuObjects();

        /// The set of a sampling that is not the default one
        struct SampledSet {
            TextureSampling sampling;
            VulkanTexturePipeline::DescriptorAllocation allocation;  ///< a null set: it could not be made
        };

        // The one that keeps track of this texture; null before SetLoaded() and once it took the objects
        VulkanTexturePipeline* _pipeline = nullptr;

        VkDevice _device = VK_NULL_HANDLE;
        VkDescriptorPool _descriptorPool = VK_NULL_HANDLE;

        VkImage _image = VK_NULL_HANDLE;
        VkDeviceMemory _memory = VK_NULL_HANDLE;
        VkImageView _imageView = VK_NULL_HANDLE;
        VkDescriptorSet _descriptorSet = VK_NULL_HANDLE;
        Vector<SampledSet> _sampledSets;  // of the samplings it was bound with

        PoolString _path;
        ResourceState _state = ResourceState::Unloaded;
        float _width = 0.0f;
        float _height = 0.0f;
        uint32_t _mipLevels = 1;
        uint64_t _memoryUsage = 0;  // the pixels of every level
    };

}  // namespace BECore
