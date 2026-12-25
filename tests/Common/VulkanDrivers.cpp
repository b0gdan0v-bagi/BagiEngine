#include "VulkanDrivers.h"

#if defined(PLATFORM_WINDOWS)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#endif

namespace BECore::Tests {

#if defined(PLATFORM_WINDOWS)

    namespace {

        VkInstance MakeInstance() {
            // The one next to the executable (be_deploy_vulkan_loader), which the backends use too
            const HMODULE loader = LoadLibraryA("vulkan-1.dll");
            const auto getProc = loader ? reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(loader, "vkGetInstanceProcAddr")) : nullptr;
            const auto create = getProc ? reinterpret_cast<PFN_vkCreateInstance>(getProc(nullptr, "vkCreateInstance")) : nullptr;
            VkInstanceCreateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
            VkInstance instance = VK_NULL_HANDLE;
            if (!create || create(&info, nullptr, &instance) != VK_SUCCESS) {
                return VK_NULL_HANDLE;
            }
            return instance;
        }

    }  // namespace

    void KeepVulkanDriversLoaded() {
        [[maybe_unused]] static const VkInstance held = MakeInstance();
    }

#else

    void KeepVulkanDriversLoaded() {}

#endif

}  // namespace BECore::Tests
