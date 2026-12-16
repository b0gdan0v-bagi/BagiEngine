#include "VulkanGpuResources.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreVulkan/Gpu/VulkanGpuBuffer.h>
#include <CoreVulkan/Gpu/VulkanGpuDepthTexture.h>
#include <CoreVulkan/VulkanDevice.h>
#include <CoreVulkan/VulkanTexturePipeline.h>

namespace BECore {

    namespace {

        // Set 0 of a pipeline, of the first `bindingCount` of these: none, the Frame block, and the frame storage behind it
        VkDescriptorSetLayout CreateFrameSetLayout(VkDevice device, uint32_t bindingCount) {
            const Array<VkDescriptorSetLayoutBinding, 2> bindings{{{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
                                                                   {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr}}};

            VkDescriptorSetLayoutCreateInfo layoutInfo{};
            layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
            layoutInfo.bindingCount = bindingCount;
            layoutInfo.pBindings = bindings.data();

            VkDescriptorSetLayout layout = VK_NULL_HANDLE;
            if (vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &layout) != VK_SUCCESS) {
                return VK_NULL_HANDLE;
            }
            return layout;
        }

        // How a shader reads a depth texture: the stored values, unfiltered (linear filtering of a depth format is not guaranteed)
        VkSampler CreateDepthSampler(VkDevice device) {
            VkSamplerCreateInfo samplerInfo{};
            samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
            samplerInfo.magFilter = VK_FILTER_NEAREST;
            samplerInfo.minFilter = VK_FILTER_NEAREST;
            samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
            samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;

            VkSampler sampler = VK_NULL_HANDLE;
            if (vkCreateSampler(device, &samplerInfo, nullptr, &sampler) != VK_SUCCESS) {
                return VK_NULL_HANDLE;
            }
            return sampler;
        }

        bool DeviceHasFloatTargets(VkPhysicalDevice device) {
            VkFormatProperties properties{};
            vkGetPhysicalDeviceFormatProperties(device, kVulkanFloatColorFormat, &properties);
            constexpr VkFormatFeatureFlags kFeatures =
                VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
            return (properties.optimalTilingFeatures & kFeatures) == kFeatures;
        }

    }  // namespace

    VulkanGpuResources::~VulkanGpuResources() {
        Destroy();
    }

    bool VulkanGpuResources::Initialize(const Setup& setup) {
        ASSERT(_setup.device == nullptr && setup.device != nullptr && setup.texturePipeline != nullptr);
        _setup = setup;
        const VkDevice device = setup.device->GetDevice();

        _pipelineContext.device = device;
        _pipelineContext.colorFormat = setup.colorFormat;
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(setup.device->GetPhysicalDevice(), &properties);
        _pipelineContext.maxBoundDescriptorSets = properties.limits.maxBoundDescriptorSets;
        _pipelineContext.textureSetLayout = setup.texturePipeline->GetDescriptorSetLayout();
        _pipelineContext.frameSetLayout = CreateFrameSetLayout(device, 1);
        _pipelineContext.emptySetLayout = CreateFrameSetLayout(device, 0);
        _pipelineContext.frameStorageSetLayout = CreateFrameSetLayout(device, 2);
        _depthSampler = CreateDepthSampler(device);
        _floatTargets = DeviceHasFloatTargets(setup.device->GetPhysicalDevice());
        if (_pipelineContext.frameSetLayout == VK_NULL_HANDLE || _pipelineContext.emptySetLayout == VK_NULL_HANDLE || _pipelineContext.frameStorageSetLayout == VK_NULL_HANDLE ||
            _depthSampler == VK_NULL_HANDLE) {
            LOG_ERROR("Vulkan: the descriptor set layouts and the depth sampler of the GPU device could not be made");
            Destroy();
            return false;
        }

        _renderPasses.Initialize(device);
        _retireQueue.Initialize(device, setup.framesInFlight, setup.frameSlot);
        _framebuffers.Initialize(device, _retireQueue);
        return true;
    }

    void VulkanGpuResources::Destroy() {
        if (_setup.device == nullptr) {
            return;
        }
        const VkDevice device = _setup.device->GetDevice();
        _framebuffers.Clear();
        _retireQueue.Destroy();
        _renderPasses.Destroy();
        vkDestroyDescriptorSetLayout(device, _pipelineContext.frameSetLayout, nullptr);
        vkDestroyDescriptorSetLayout(device, _pipelineContext.emptySetLayout, nullptr);
        vkDestroyDescriptorSetLayout(device, _pipelineContext.frameStorageSetLayout, nullptr);
        vkDestroySampler(device, _depthSampler, nullptr);
        _depthSampler = VK_NULL_HANDLE;
        _floatTargets = false;
        _pipelineContext = {};
        _setup = {};
    }

    IntrusivePtr<IGpuBuffer> VulkanGpuResources::CreateBuffer(const BufferDesc& desc, Span<const std::byte> initial) {
        if (_setup.device == nullptr) {
            return {};
        }
        return VulkanGpuBuffer::Create(*_setup.device, _setup.commandPool, _retireQueue, desc, initial);
    }

    std::expected<IntrusivePtr<IGpuPipeline>, String> VulkanGpuResources::CreatePipeline(const PipelineDesc& desc) {
        if (_setup.device == nullptr) {
            return std::unexpected(String("Vulkan: the GPU device is destroyed, it makes no pipeline"));
        }
        if (desc.colorAttachment && !SupportsColorFormat(desc.colorFormat)) {
            return std::unexpected(
                Format("Vulkan: pipeline '{}' has the color format {}, which this device does not draw into", desc.debugName.ToStringView(), EnumUtils<ColorFormat>::ToString(desc.colorFormat)));
        }
        std::expected<IntrusivePtr<VulkanGpuPipeline>, String> pipeline = VulkanGpuPipeline::Create(_pipelineContext, _renderPasses, _retireQueue, desc);
        if (!pipeline) {
            return std::unexpected(std::move(pipeline.error()));
        }
        return IntrusivePtr<IGpuPipeline>(std::move(*pipeline));
    }

    IntrusivePtr<IGpuDepthTexture> VulkanGpuResources::CreateDepthTexture(uint32_t width, uint32_t height) {
        if (_setup.device == nullptr) {
            return {};
        }
        return VulkanGpuDepthTexture::Create(*_setup.device, {_setup.texturePipeline, _depthSampler}, _retireQueue, _framebuffers, width, height);
    }

}  // namespace BECore
