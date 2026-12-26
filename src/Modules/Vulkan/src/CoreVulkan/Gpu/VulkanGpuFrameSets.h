#pragma once

#include <BECore/Types/Containers.h>
#include <cstddef>
#include <cstdint>
#include <vulkan/vulkan.h>

namespace BECore {

    /**
     * The descriptor sets of one set 0 layout that holds more than the Frame constants: any of the constants (a dynamic uniform buffer, binding
     * 0), the storage block (binding 1) and the screen texture (binding 2). A frame writes a set for each combination it binds and never writes
     * it again before its slot comes round, so no set a recorded draw uses is updated. BeginFrame() rewinds a slot; call it only after the fence
     * of that slot was waited on. A rewound slot matches nothing, so a handle that was destroyed and given out again never finds an old set. The
     * sets are kept, so a steady scene allocates nothing after its first frames. Main thread only.
     */
    class VulkanGpuFrameSets {
    public:
        /// What one set names; a null handle leaves its binding unwritten
        struct Key {
            VkBuffer constants = VK_NULL_HANDLE;  ///< of the VulkanGpuUniformRing
            VkBuffer storage = VK_NULL_HANDLE;
            VkDeviceSize offset = 0;  ///< of the block in `storage`
            VkDeviceSize size = 0;
            /// The set of a texture slot (VulkanTexture's, a depth texture's, a target's), whose image and sampler are copied to binding 2
            VkDescriptorSet screen = VK_NULL_HANDLE;

            bool operator==(const Key&) const = default;
        };

        VulkanGpuFrameSets() = default;
        ~VulkanGpuFrameSets() = default;

        VulkanGpuFrameSets(const VulkanGpuFrameSets&) = delete;
        VulkanGpuFrameSets& operator=(const VulkanGpuFrameSets&) = delete;

        void Initialize(VkDevice device, VkDescriptorSetLayout setLayout, uint32_t framesInFlight);
        /// The GPU must be idle. Safe to repeat
        void Destroy();

        void BeginFrame(uint32_t slot);

        /// The set of @p key in @p slot, bound with the dynamic offset of the constants. VK_NULL_HANDLE (logged) when none can be had
        [[nodiscard]] VkDescriptorSet Get(uint32_t slot, const Key& key);

    private:
        struct Entry {
            VkDescriptorSet set = VK_NULL_HANDLE;
            Key key;
        };

        struct FrameSlot {
            Vector<VkDescriptorPool> pools;
            Vector<Entry> entries;  ///< every set of the pools
            size_t used = 0;        ///< the first ones, written in this frame
        };

        [[nodiscard]] bool AddPool(FrameSlot& slot);

        VkDevice _device = VK_NULL_HANDLE;
        VkDescriptorSetLayout _setLayout = VK_NULL_HANDLE;
        Vector<FrameSlot> _slots;
    };

}  // namespace BECore
