#include "VulkanGpuResources.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreVulkan/Gpu/VulkanGpuBuffer.h>
#include <CoreVulkan/Gpu/VulkanGpuDepthTexture.h>
#include <CoreVulkan/VulkanDevice.h>

namespace BECore {

    namespace {

        // One binding, or none: set 0 of a pipeline
        VkDescriptorSetLayout CreateFrameSetLayout(VkDevice device, uint32_t bindingCount) {
            VkDescriptorSetLayoutBinding binding{};
            binding.binding = 0;
            binding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
            binding.descriptorCount = 1;
            binding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

            VkDescriptorSetLayoutCreateInfo layoutInfo{};
            layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
            layoutInfo.bindingCount = bindingCount;
            layoutInfo.pBindings = &binding;

            VkDescriptorSetLayout layout = VK_NULL_HANDLE;
            if (vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &layout) != VK_SUCCESS) {
                return VK_NULL_HANDLE;
            }
            return layout;
        }

    }  // namespace

    VulkanGpuResources::~VulkanGpuResources() {
        Destroy();
    }

    bool VulkanGpuResources::Initialize(const Setup& setup) {
        ASSERT(_setup.device == nullptr && setup.device != nullptr);
        _setup = setup;
        const VkDevice device = setup.device->GetDevice();

        _pipelineContext.device = device;
        _pipelineContext.colorFormat = setup.colorFormat;
        _pipelineContext.textureSetLayout = setup.textureSetLayout;
        _pipelineContext.frameSetLayout = CreateFrameSetLayout(device, 1);
        _pipelineContext.emptySetLayout = CreateFrameSetLayout(device, 0);
        if (_pipelineContext.frameSetLayout == VK_NULL_HANDLE || _pipelineContext.emptySetLayout == VK_NULL_HANDLE) {
            LOG_ERROR("Vulkan: the descriptor set layouts of the GPU device could not be made");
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
        return VulkanGpuDepthTexture::Create(*_setup.device, _retireQueue, _framebuffers, width, height);
    }

}  // namespace BECore
