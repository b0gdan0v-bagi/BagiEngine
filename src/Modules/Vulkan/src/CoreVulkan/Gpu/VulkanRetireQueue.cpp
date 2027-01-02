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

    VulkanRetireQueue::~VulkanRetireQueue() {
        Destroy();
    }

    void VulkanRetireQueue::Initialize(VkDevice device, uint32_t framesInFlight, uint32_t slot) {
        ASSERT(_device == VK_NULL_HANDLE && device != VK_NULL_HANDLE && slot < framesInFlight);
        _device = device;
        _pending.resize(framesInFlight);
        _newestSlot = slot;
    }

    void VulkanRetireQueue::AddCopy(const VulkanGpuHandles& copy) {
        ASSERT(_device != VK_NULL_HANDLE && copy.fence != VK_NULL_HANDLE);
        DestroyFinishedCopies();
        _copies.push_back(copy);
    }

    void VulkanRetireQueue::BeginFrame(uint32_t slot) {
        if (_device == VK_NULL_HANDLE) {
            return;
        }
        ASSERT(slot < _pending.size());
        DestroyFinishedCopies();
        DestroyFinished(_pending[slot]);
        _newestSlot = slot;
    }

    void VulkanRetireQueue::Destroy() {
        if (_device == VK_NULL_HANDLE) {
            return;
        }
        for (VulkanGpuHandles& copy : _copies) {
            copy.Destroy(_device);
        }
        for (Vector<Released>& pending : _pending) {
            for (Released& released : pending) {
                released.handles.Destroy(_device);
            }
        }
        _owners.ReleaseAll([this](VulkanGpuHandles& handles) { handles.Destroy(_device); });
        _pending.clear();
        _copies.clear();
        _finishedCopies = 0;
        _device = VK_NULL_HANDLE;
    }

    size_t VulkanRetireQueue::GetPendingCount() const {
        size_t count = 0;
        for (const Vector<Released>& pending : _pending) {
            count += pending.size();
        }
        return count;
    }

    void VulkanRetireQueue::Adopt(VulkanOwnedHandles& owned) {
        ASSERT(_device != VK_NULL_HANDLE);
        _owners.Add(owned);
    }

    void VulkanRetireQueue::Release(VulkanOwnedHandles& owned) {
        _owners.Release(owned, [this](const VulkanGpuHandles& handles) { _pending[_newestSlot].push_back({handles, _finishedCopies + _copies.size()}); });
    }

    bool VulkanRetireQueue::IsRunning(VkFence fence) const {
        // A lost device answers an error, not VK_NOT_READY: its objects go
        return fence != VK_NULL_HANDLE && vkGetFenceStatus(_device, fence) == VK_NOT_READY;
    }

    void VulkanRetireQueue::DestroyFinishedCopies() {
        const auto running = std::find_if(_copies.begin(), _copies.end(), [this](const VulkanGpuHandles& copy) { return IsRunning(copy.fence); });
        for (auto copy = _copies.begin(); copy != running; ++copy) {
            copy->Destroy(_device);
        }
        _finishedCopies += static_cast<uint64_t>(running - _copies.begin());
        _copies.erase(_copies.begin(), running);
    }

    void VulkanRetireQueue::DestroyFinished(Vector<Released>& pending) {
        size_t kept = 0;
        for (Released& released : pending) {
            if (released.copiesBefore > _finishedCopies || IsRunning(released.handles.fence)) {
                pending[kept++] = released;
            } else {
                released.handles.Destroy(_device);
            }
        }
        pending.erase(pending.begin() + kept, pending.end());
    }

}  // namespace BECore
