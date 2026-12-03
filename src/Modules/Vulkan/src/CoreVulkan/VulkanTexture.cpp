#include "VulkanTexture.h"

#include <CoreVulkan/VulkanTexturePipeline.h>
#include <Generated/VulkanTexture.gen.hpp>

namespace BECore {

    VulkanTexture::~VulkanTexture() {
        if (_pipeline != nullptr) {
            _pipeline->Forget(*this);
            DestroyGpuObjects();
        }
    }

    void VulkanTexture::DestroyGpuObjects() {
        // Vulkan takes a null handle in the calls that destroy
        if (_descriptorSet != VK_NULL_HANDLE && _descriptorPool != VK_NULL_HANDLE) {
            vkFreeDescriptorSets(_device, _descriptorPool, 1, &_descriptorSet);
        }
        vkDestroyImageView(_device, _imageView, nullptr);
        vkDestroyImage(_device, _image, nullptr);
        vkFreeMemory(_device, _memory, nullptr);
        _descriptorSet = VK_NULL_HANDLE;
        _imageView = VK_NULL_HANDLE;
        _image = VK_NULL_HANDLE;
        _memory = VK_NULL_HANDLE;
        _pipeline = nullptr;
    }

    ResourceState VulkanTexture::GetState() const {
        return _state;
    }

    PoolString VulkanTexture::GetPath() const {
        return _path;
    }

    uint64_t VulkanTexture::GetMemoryUsage() const {
        return static_cast<uint64_t>(_width * _height * 4);
    }

    PoolString VulkanTexture::GetTypeName() const {
        return "VulkanTexture"_intern;
    }

    float VulkanTexture::GetWidth() const {
        return _width;
    }

    float VulkanTexture::GetHeight() const {
        return _height;
    }

    void VulkanTexture::SetLoaded(PoolString path, VulkanTexturePipeline& pipeline, VkDevice device, VkDescriptorPool descriptorPool, VkImage image, VkDeviceMemory memory,
                                  VkImageView imageView, VkDescriptorSet descriptorSet, float width, float height) {
        pipeline.Adopt(*this);
        _pipeline = &pipeline;
        _path = path;
        _device = device;
        _descriptorPool = descriptorPool;
        _image = image;
        _memory = memory;
        _imageView = imageView;
        _descriptorSet = descriptorSet;
        _width = width;
        _height = height;
        _state = ResourceState::Loaded;
    }

    void VulkanTexture::SetFailed(PoolString path) {
        _path = path;
        _state = ResourceState::Failed;
    }

}  // namespace BECore
