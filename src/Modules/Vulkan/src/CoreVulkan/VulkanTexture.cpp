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
        return _memoryUsage;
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

    bool VulkanTexture::TakeContent(ITexture& fresh) {
        auto* other = dynamic_cast<VulkanTexture*>(&fresh);
        if (!other || other->_state != ResourceState::Loaded) {
            return false;
        }
        // A pipeline knows its textures by address, and a failed texture is known to none: the record follows the Vulkan objects
        if (_pipeline != other->_pipeline) {
            if (_pipeline) {
                _pipeline->Forget(*this);
                _pipeline->Adopt(*other);
            }
            if (other->_pipeline) {
                other->_pipeline->Forget(*other);
                other->_pipeline->Adopt(*this);
            }
        }
        std::swap(_pipeline, other->_pipeline);
        std::swap(_device, other->_device);
        std::swap(_descriptorPool, other->_descriptorPool);
        std::swap(_image, other->_image);
        std::swap(_memory, other->_memory);
        std::swap(_imageView, other->_imageView);
        std::swap(_descriptorSet, other->_descriptorSet);
        std::swap(_state, other->_state);
        std::swap(_width, other->_width);
        std::swap(_height, other->_height);
        std::swap(_mipLevels, other->_mipLevels);
        std::swap(_memoryUsage, other->_memoryUsage);
        return true;
    }

    void VulkanTexture::SetLoaded(PoolString path, VulkanTexturePipeline& pipeline, VkDevice device, VkDescriptorPool descriptorPool, VkImage image, VkDeviceMemory memory, VkImageView imageView,
                                  VkDescriptorSet descriptorSet, uint32_t width, uint32_t height, uint32_t mipLevels, uint64_t memoryUsage) {
        pipeline.Adopt(*this);
        _pipeline = &pipeline;
        _path = path;
        _device = device;
        _descriptorPool = descriptorPool;
        _image = image;
        _memory = memory;
        _imageView = imageView;
        _descriptorSet = descriptorSet;
        _width = static_cast<float>(width);
        _height = static_cast<float>(height);
        _mipLevels = mipLevels;
        _memoryUsage = memoryUsage;
        _state = ResourceState::Loaded;
    }

    void VulkanTexture::SetFailed(PoolString path) {
        _path = path;
        _state = ResourceState::Failed;
    }

}  // namespace BECore
