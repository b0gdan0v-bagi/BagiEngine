#include "VulkanRetireQueue.h"

namespace BECore {

    void VulkanGpuHandles::Destroy(VkDevice device) {
        // Vulkan takes a null handle in each of these; what uses another object goes before it
        vkDestroyFramebuffer(device, framebuffer, nullptr);
        vkDestroyRenderPass(device, renderPass, nullptr);
        vkDestroyPipeline(device, pipeline, nullptr);
        vkDestroyPipelineLayout(device, pipelineLayout, nullptr);
        if (descriptorSet != VK_NULL_HANDLE) {
            vkFreeDescriptorSets(device, descriptorPool, 1, &descriptorSet);
        }
        vkDestroySampler(device, sampler, nullptr);
        vkDestroyImageView(device, imageView, nullptr);
        vkDestroyImage(device, image, nullptr);
        vkDestroyBuffer(device, buffer, nullptr);
        vkFreeMemory(device, memory, nullptr);
        if (commandBuffer != VK_NULL_HANDLE) {
            vkFreeCommandBuffers(device, commandPool, 1, &commandBuffer);
        }
        vkDestroyFence(device, fence, nullptr);
        *this = {};
    }

    VulkanOwnedHandles::VulkanOwnedHandles(VulkanRetireQueue& queue, const VulkanGpuHandles& handles) : _queue(&queue), _handles(handles) {
        queue.Adopt(*this);
    }

    VulkanOwnedHandles::~VulkanOwnedHandles() {
        if (_queue != nullptr) {
            _queue->Release(*this);
        }
    }

    VulkanRetireQueue::~VulkanRetireQueue() {
        Destroy();
    }

    void VulkanRetireQueue::Initialize(VkDevice device, uint32_t framesInFlight, uint32_t slot) {
        ASSERT(_device == VK_NULL_HANDLE && device != VK_NULL_HANDLE && slot < framesInFlight);
        _device = device;
        _pending.resize(framesInFlight);
        _newestSlot = slot;
    }

    void VulkanRetireQueue::BeginFrame(uint32_t slot) {
        if (_device == VK_NULL_HANDLE) {
            return;
        }
        ASSERT(slot < _pending.size());
        DestroyFinished(_pending[slot]);
        _newestSlot = slot;
    }

    void VulkanRetireQueue::Destroy() {
        if (_device == VK_NULL_HANDLE) {
            return;
        }
        for (Vector<VulkanGpuHandles>& pending : _pending) {
            DestroyPending(pending);
        }
        for (VulkanOwnedHandles* owner : _owners) {
            owner->_handles.Destroy(_device);
            owner->_queue = nullptr;
        }
        _owners.clear();
        _pending.clear();
        _device = VK_NULL_HANDLE;
    }

    size_t VulkanRetireQueue::GetPendingCount() const {
        size_t count = 0;
        for (const Vector<VulkanGpuHandles>& pending : _pending) {
            count += pending.size();
        }
        return count;
    }

    void VulkanRetireQueue::Adopt(VulkanOwnedHandles& owner) {
        ASSERT(_device != VK_NULL_HANDLE);
        _owners.push_back(&owner);
    }

    void VulkanRetireQueue::Release(VulkanOwnedHandles& owner) {
        const auto found = std::find(_owners.begin(), _owners.end(), &owner);
        ASSERT(found != _owners.end());
        _owners.erase_unsorted(found);
        _pending[_newestSlot].push_back(owner._handles);
    }

    void VulkanRetireQueue::DestroyFinished(Vector<VulkanGpuHandles>& pending) {
        size_t kept = 0;
        for (VulkanGpuHandles& handles : pending) {
            // A lost device answers an error, not VK_NOT_READY: its objects go
            if (handles.fence != VK_NULL_HANDLE && vkGetFenceStatus(_device, handles.fence) == VK_NOT_READY) {
                pending[kept++] = handles;
            } else {
                handles.Destroy(_device);
            }
        }
        pending.erase(pending.begin() + kept, pending.end());
    }

    void VulkanRetireQueue::DestroyPending(Vector<VulkanGpuHandles>& pending) {
        for (VulkanGpuHandles& handles : pending) {
            handles.Destroy(_device);
        }
        pending.clear();
    }

}  // namespace BECore
