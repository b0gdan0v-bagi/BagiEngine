#include "VulkanDevice.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/TextureSampling.h>
#include <CoreVulkan/VulkanFramePolicy.h>
#include <CoreVulkan/VulkanResult.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>
#include <SDL3/SDL_vulkan.h>

namespace BECore {

    static constexpr const char* kDeviceExtensions[] = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME,
    };

    namespace {

        // Its name macro is in vulkan_beta.h only. A device that advertises the extension must have it enabled
        constexpr const char* kPortabilitySubsetExtension = "VK_KHR_portability_subset";

        bool HasExtension(Span<const VkExtensionProperties> available, const char* name) {
            for (const VkExtensionProperties& extension : available) {
                if (strcmp(name, extension.extensionName) == 0) {
                    return true;
                }
            }
            return false;
        }

        bool ContainsName(Span<const char* const> names, const char* name) {
            for (const char* candidate : names) {
                if (strcmp(name, candidate) == 0) {
                    return true;
                }
            }
            return false;
        }

        bool HasInstanceExtension(const char* name) {
            uint32_t count = 0;
            vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
            Vector<VkExtensionProperties> available(count);
            vkEnumerateInstanceExtensionProperties(nullptr, &count, available.data());
            return HasExtension(available, name);
        }

        Vector<VkExtensionProperties> ListDeviceExtensions(VkPhysicalDevice device) {
            uint32_t count = 0;
            vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr);
            Vector<VkExtensionProperties> available(count);
            vkEnumerateDeviceExtensionProperties(device, nullptr, &count, available.data());
            return available;
        }

        // UINT32_MAX when the device has no graphics queue family
        uint32_t FindGraphicsFamily(VkPhysicalDevice device) {
            uint32_t count = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
            Vector<VkQueueFamilyProperties> families(count);
            vkGetPhysicalDeviceQueueFamilyProperties(device, &count, families.data());
            for (uint32_t i = 0; i < count; ++i) {
                if (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
                    return i;
                }
            }
            return UINT32_MAX;
        }

    }  // namespace

    bool VulkanDevice::InitializeInstance(SDL_Window* window) {
        uint32_t sdlExtCount = 0;
        const char* const* sdlExts = SDL_Vulkan_GetInstanceExtensions(&sdlExtCount);
        if (!sdlExts || CreateInstance({sdlExts, sdlExtCount}) != VK_SUCCESS) {
            LOG_ERROR("Vulkan: Failed to create VkInstance");
            return false;
        }
        return true;
    }

    bool VulkanDevice::InitializeDevice(VkSurfaceKHR surface) {
        if (!PickPhysicalDevice(surface)) {
            LOG_ERROR("Vulkan: No suitable GPU found");
            return false;
        }
        if (!CreateLogicalDevice(kDeviceExtensions)) {
            LOG_ERROR("Vulkan: Failed to create VkDevice");
            return false;
        }
        return true;
    }

    std::expected<void, VulkanDeviceError> VulkanDevice::InitializeHeadlessInstance() {
        const VkResult result = CreateInstance({});
        if (result == VK_ERROR_INCOMPATIBLE_DRIVER) {
            return std::unexpected(VulkanDeviceError::NoDriver);
        }
        if (!VulkanSucceeded(result, "vkCreateInstance")) {
            return std::unexpected(VulkanDeviceError::Failed);
        }
        return {};
    }

    std::expected<Vector<VkPhysicalDevice>, VulkanDeviceError> VulkanDevice::ListGraphicsDevices() const {
        uint32_t count = 0;
        VkResult result = vkEnumeratePhysicalDevices(_instance, &count, nullptr);
        if (result == VK_SUCCESS && count == 0) {
            return std::unexpected(VulkanDeviceError::NoDriver);
        }
        Vector<VkPhysicalDevice> devices(count);
        if (result == VK_SUCCESS) {
            result = vkEnumeratePhysicalDevices(_instance, &count, devices.data());
        }
        if (!VulkanSucceeded(result, "vkEnumeratePhysicalDevices")) {
            return std::unexpected(VulkanDeviceError::Failed);
        }

        Vector<VkPhysicalDevice> graphics;
        for (VkPhysicalDevice device : devices) {
            if (FindGraphicsFamily(device) != UINT32_MAX) {
                graphics.push_back(device);
            }
        }
        if (graphics.empty()) {
            LOG_ERROR("Vulkan: No GPU has a graphics queue");
            return std::unexpected(VulkanDeviceError::Failed);
        }
        return graphics;
    }

    std::expected<void, VulkanDeviceError> VulkanDevice::InitializeHeadlessDevice(VkPhysicalDevice device) {
        const uint32_t family = FindGraphicsFamily(device);
        if (family == UINT32_MAX) {
            LOG_ERROR("Vulkan: The GPU has no graphics queue");
            return std::unexpected(VulkanDeviceError::Failed);
        }
        _physicalDevice = device;
        _queueFamilies = {family, family};

        if (!CreateLogicalDevice({})) {
            LOG_ERROR("Vulkan: Failed to create VkDevice");
            return std::unexpected(VulkanDeviceError::Failed);
        }
        return {};
    }

    bool VulkanDevice::CanPresentTo(VkSurfaceKHR surface) const {
        VkBool32 supported = VK_FALSE;
        return VulkanSucceeded(vkGetPhysicalDeviceSurfaceSupportKHR(_physicalDevice, _queueFamilies.presentFamily, surface, &supported), "vkGetPhysicalDeviceSurfaceSupportKHR") &&
               supported == VK_TRUE;
    }

    void VulkanDevice::Destroy() {
        if (_device != VK_NULL_HANDLE) {
            vkDestroyDevice(_device, nullptr);
            _device = VK_NULL_HANDLE;
        }
        if (_instance != VK_NULL_HANDLE) {
            vkDestroyInstance(_instance, nullptr);
            _instance = VK_NULL_HANDLE;
        }
        _physicalDevice = VK_NULL_HANDLE;
    }

    VkResult VulkanDevice::CreateInstance(Span<const char* const> required) {
        Vector<const char*> extensions(required.begin(), required.end());
        VkInstanceCreateFlags flags = 0;
        // Without it the loader hides a portability driver, one that does not conform in full (MoltenVK)
        if (HasInstanceExtension(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
            // SDL's list has the extension already where it is offered
            if (!ContainsName(required, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
                extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
            }
            flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
        }

        VkApplicationInfo appInfo{};
        appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        appInfo.pApplicationName = "BagiEngine";
        appInfo.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
        appInfo.pEngineName = "BagiEngine";
        appInfo.engineVersion = VK_MAKE_VERSION(1, 0, 0);
        appInfo.apiVersion = VK_API_VERSION_1_3;

        VkInstanceCreateInfo createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        createInfo.flags = flags;
        createInfo.pApplicationInfo = &appInfo;
        createInfo.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
        createInfo.ppEnabledExtensionNames = extensions.data();
        createInfo.enabledLayerCount = 0;

        return vkCreateInstance(&createInfo, nullptr, &_instance);
    }

    bool VulkanDevice::PickPhysicalDevice(VkSurfaceKHR surface) {
        uint32_t count = 0;
        vkEnumeratePhysicalDevices(_instance, &count, nullptr);
        if (count == 0) {
            return false;
        }

        Vector<VkPhysicalDevice> devices(count);
        vkEnumeratePhysicalDevices(_instance, &count, devices.data());

        // Prefer discrete GPU; fall back to the first suitable device
        VkPhysicalDevice fallback = VK_NULL_HANDLE;
        for (VkPhysicalDevice device : devices) {
            if (!IsDeviceSuitable(device, surface)) {
                continue;
            }
            VkPhysicalDeviceProperties props{};
            vkGetPhysicalDeviceProperties(device, &props);
            if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
                _physicalDevice = device;
                _queueFamilies = FindQueueFamilies(device, surface);
                LOG_INFO("Vulkan: Selected discrete GPU: {}", props.deviceName);
                return true;
            }
            if (fallback == VK_NULL_HANDLE) {
                fallback = device;
                _queueFamilies = FindQueueFamilies(device, surface);
            }
        }

        if (fallback != VK_NULL_HANDLE) {
            _physicalDevice = fallback;
            VkPhysicalDeviceProperties props{};
            vkGetPhysicalDeviceProperties(_physicalDevice, &props);
            LOG_INFO("Vulkan: Selected GPU: {}", props.deviceName);
            return true;
        }
        return false;
    }

    bool VulkanDevice::CreateLogicalDevice(Span<const char* const> required) {
        Vector<const char*> extensions(required.begin(), required.end());
        if (HasExtension(ListDeviceExtensions(_physicalDevice), kPortabilitySubsetExtension)) {
            extensions.push_back(kPortabilitySubsetExtension);
        }

        const uint32_t gfx = _queueFamilies.graphicsFamily;
        const uint32_t present = _queueFamilies.presentFamily;

        Vector<VkDeviceQueueCreateInfo> queueInfos;
        const float priority = 1.0f;

        VkDeviceQueueCreateInfo queueInfo{};
        queueInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queueInfo.queueFamilyIndex = gfx;
        queueInfo.queueCount = 1;
        queueInfo.pQueuePriorities = &priority;
        queueInfos.push_back(queueInfo);

        if (present != gfx) {
            queueInfo.queueFamilyIndex = present;
            queueInfos.push_back(queueInfo);
        }

        VkPhysicalDeviceFeatures supported{};
        vkGetPhysicalDeviceFeatures(_physicalDevice, &supported);
        // The block formats of cooked textures, each where the device has it
        VkPhysicalDeviceFeatures features{};
        features.textureCompressionASTC_LDR = supported.textureCompressionASTC_LDR;
        features.textureCompressionBC = supported.textureCompressionBC;
        features.textureCompressionETC2 = supported.textureCompressionETC2;
        features.samplerAnisotropy = supported.samplerAnisotropy;

        VkDeviceCreateInfo createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        createInfo.queueCreateInfoCount = static_cast<uint32_t>(queueInfos.size());
        createInfo.pQueueCreateInfos = queueInfos.data();
        createInfo.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
        createInfo.ppEnabledExtensionNames = extensions.data();
        createInfo.pEnabledFeatures = &features;

        if (vkCreateDevice(_physicalDevice, &createInfo, nullptr, &_device) != VK_SUCCESS) {
            return false;
        }

        vkGetDeviceQueue(_device, gfx, 0, &_graphicsQueue);
        vkGetDeviceQueue(_device, present, 0, &_presentQueue);
        _features = features;
        return true;
    }

    VkFormat VulkanDevice::ToBlockVkFormat(TextureBlockFormat format) {
        switch (format) {
            case TextureBlockFormat::Astc4x4:
                return VK_FORMAT_ASTC_4x4_SRGB_BLOCK;
            case TextureBlockFormat::Bc7:
                return VK_FORMAT_BC7_SRGB_BLOCK;
            case TextureBlockFormat::Etc2Rgba8:
                return VK_FORMAT_ETC2_R8G8B8A8_SRGB_BLOCK;
        }
        FATALERROR("Unknown block format");
        return VK_FORMAT_UNDEFINED;
    }

    bool VulkanDevice::SamplesBlockFormat(TextureBlockFormat format) const {
        if (_device == VK_NULL_HANDLE) {
            return false;
        }
        VkBool32 enabled = VK_FALSE;
        switch (format) {
            case TextureBlockFormat::Astc4x4:
                enabled = _features.textureCompressionASTC_LDR;
                break;
            case TextureBlockFormat::Bc7:
                enabled = _features.textureCompressionBC;
                break;
            case TextureBlockFormat::Etc2Rgba8:
                enabled = _features.textureCompressionETC2;
                break;
        }
        constexpr VkFormatFeatureFlags kNeeded = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
        VkFormatProperties properties{};
        vkGetPhysicalDeviceFormatProperties(_physicalDevice, ToBlockVkFormat(format), &properties);
        return enabled == VK_TRUE && (properties.optimalTilingFeatures & kNeeded) == kNeeded;
    }

    bool VulkanDevice::SamplesHdrFormat() const {
        if (_device == VK_NULL_HANDLE) {
            return false;
        }
        constexpr VkFormatFeatureFlags kNeeded = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
        VkFormatProperties properties{};
        vkGetPhysicalDeviceFormatProperties(_physicalDevice, VK_FORMAT_R16G16B16A16_SFLOAT, &properties);
        return (properties.optimalTilingFeatures & kNeeded) == kNeeded;
    }

    uint32_t VulkanDevice::GetMaxImageDimension2D() const {
        if (_device == VK_NULL_HANDLE) {
            return 0;
        }
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(_physicalDevice, &props);
        return props.limits.maxImageDimension2D;
    }

    bool VulkanDevice::TakesAttachment(uint32_t width, uint32_t height) const {
        if (_device == VK_NULL_HANDLE || width == 0 || height == 0) {
            return false;
        }
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(_physicalDevice, &props);
        const VkPhysicalDeviceLimits& limits = props.limits;
        return width <= std::min(limits.maxImageDimension2D, limits.maxFramebufferWidth) && height <= std::min(limits.maxImageDimension2D, limits.maxFramebufferHeight);
    }

    VkImageUsageFlags VulkanDevice::GetSampledImageExtraUsage(VkFormat format) const {
        constexpr uint32_t kIntelVendorId = 0x8086;
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(_physicalDevice, &props);
        if (props.vendorID != kIntelVendorId) {
            return 0;
        }
        // Intel's Windows driver (UHD 770, 101.7082) shows the content of some mip levels of a plain sampled RGBA8 image in the wrong place.
        // The widths found: 258 to 263, 322, 323, 386 to 391 and 1026 to 1031. As a colour attachment too the image showed right at all of
        // them. No block format can be one; BC7, tried at every fourth width from 512 to 1396, did not show the fault, the others were not tried
        VkFormatProperties formatProperties{};
        vkGetPhysicalDeviceFormatProperties(_physicalDevice, format, &formatProperties);
        return (formatProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) != 0 ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : 0;
    }

    uint32_t VulkanDevice::GetMaxSamplerAnisotropy() const {
        if (_device == VK_NULL_HANDLE || _features.samplerAnisotropy != VK_TRUE) {
            return 1;
        }
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(_physicalDevice, &props);
        return ClampAnisotropy(kMaxTextureAnisotropy, static_cast<uint32_t>(props.limits.maxSamplerAnisotropy));
    }

    uint32_t VulkanDevice::GetTimestampValidBits() const {
        uint32_t count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(_physicalDevice, &count, nullptr);
        Vector<VkQueueFamilyProperties> families(count);
        vkGetPhysicalDeviceQueueFamilyProperties(_physicalDevice, &count, families.data());
        return _queueFamilies.graphicsFamily < count ? families[_queueFamilies.graphicsFamily].timestampValidBits : 0;
    }

    float VulkanDevice::ReadTimestampPeriod() const {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(_physicalDevice, &props);
        return props.limits.timestampPeriod;
    }

    VulkanQueueFamilyIndices VulkanDevice::FindQueueFamilies(VkPhysicalDevice device, VkSurfaceKHR surface) const {

        VulkanQueueFamilyIndices indices;

        uint32_t count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
        Vector<VkQueueFamilyProperties> families(count);
        vkGetPhysicalDeviceQueueFamilyProperties(device, &count, families.data());

        bool queryFailed = false;
        for (uint32_t i = 0; i < count; ++i) {
            if (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
                indices.graphicsFamily = i;
            }

            // A failed query counts as no present support; only the first failing family is logged, not one line per family
            VkBool32 presentSupport = VK_FALSE;
            const VkResult supportResult = vkGetPhysicalDeviceSurfaceSupportKHR(device, i, surface, &presentSupport);
            if (supportResult != VK_SUCCESS) {
                if (!queryFailed) {
                    static_cast<void>(VulkanSucceeded(supportResult, "vkGetPhysicalDeviceSurfaceSupportKHR"));
                }
                queryFailed = true;
                presentSupport = VK_FALSE;
            }
            if (presentSupport) {
                indices.presentFamily = i;
            }

            if (indices.IsComplete()) {
                break;
            }
        }
        return indices;
    }

    bool VulkanDevice::IsDeviceSuitable(VkPhysicalDevice device, VkSurfaceKHR surface) const {
        if (!FindQueueFamilies(device, surface).IsComplete()) {
            return false;
        }

        const Vector<VkExtensionProperties> available = ListDeviceExtensions(device);
        for (const char* required : kDeviceExtensions) {
            if (!HasExtension(available, required)) {
                return false;
            }
        }

        uint32_t formatCount = 0;
        if (!VulkanSucceeded(vkGetPhysicalDeviceSurfaceFormatsKHR(device, surface, &formatCount, nullptr), "vkGetPhysicalDeviceSurfaceFormatsKHR")) {
            return false;
        }

        uint32_t presentModeCount = 0;
        if (!VulkanSucceeded(vkGetPhysicalDeviceSurfacePresentModesKHR(device, surface, &presentModeCount, nullptr), "vkGetPhysicalDeviceSurfacePresentModesKHR")) {
            return false;
        }

        return formatCount > 0 && presentModeCount > 0;
    }

    uint32_t VulkanDevice::FindMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const {
        VkPhysicalDeviceMemoryProperties memProps{};
        vkGetPhysicalDeviceMemoryProperties(_physicalDevice, &memProps);

        for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
            if ((typeFilter & (1u << i)) && (memProps.memoryTypes[i].propertyFlags & properties) == properties) {
                return i;
            }
        }
        return UINT32_MAX;
    }

    VkCommandBuffer VulkanDevice::BeginSingleTimeCommands(VkCommandPool pool) const {
        VkCommandBufferAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocInfo.commandPool = pool;
        allocInfo.commandBufferCount = 1;

        VkCommandBuffer cmd = VK_NULL_HANDLE;
        if (!VulkanSucceeded(vkAllocateCommandBuffers(_device, &allocInfo, &cmd), "vkAllocateCommandBuffers")) {
            return VK_NULL_HANDLE;
        }

        VkCommandBufferBeginInfo beginInfo{};
        beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (!VulkanSucceeded(vkBeginCommandBuffer(cmd, &beginInfo), "vkBeginCommandBuffer")) {
            vkFreeCommandBuffers(_device, pool, 1, &cmd);
            return VK_NULL_HANDLE;
        }

        return cmd;
    }

    bool VulkanDevice::EndSingleTimeCommands(VkCommandPool pool, VkCommandBuffer cmd) const {
        bool finished = false;
        if (VulkanSucceeded(vkEndCommandBuffer(cmd), "vkEndCommandBuffer")) {
            // The fence of this submit signals after everything submitted earlier on the queue, so a wait on it ends when the upload has run
            VkFenceCreateInfo fenceInfo{};
            fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
            VkFence fence = VK_NULL_HANDLE;
            const bool hasFence = VulkanSucceeded(vkCreateFence(_device, &fenceInfo, nullptr, &fence), "vkCreateFence");

            VkSubmitInfo submitInfo{};
            submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
            submitInfo.commandBufferCount = 1;
            submitInfo.pCommandBuffers = &cmd;

            // Only a submit that was accepted can be waited for
            if (VulkanSucceeded(vkQueueSubmit(_graphicsQueue, 1, &submitInfo, hasFence ? fence : VK_NULL_HANDLE), "vkQueueSubmit")) {
                VkResult fenceWait = VK_NOT_READY;  // there is nothing to wait on without a fence
                if (hasFence) {
                    fenceWait = vkWaitForFences(_device, 1, &fence, VK_TRUE, VulkanFramePolicy::kFenceTimeoutNs);
                    static_cast<void>(VulkanSucceeded(fenceWait, "vkWaitForFences"));
                }
                VkResult queueIdle = VK_NOT_READY;  // not asked
                if (fenceWait != VK_SUCCESS) {
                    // The submit may still read what the caller frees right after the return (its staging buffer), so
                    // a queue-wide wait stands in for the fence that could not be made or did not signal in time
                    queueIdle = vkQueueWaitIdle(_graphicsQueue);
                    static_cast<void>(VulkanSucceeded(queueIdle, "vkQueueWaitIdle"));
                }
                finished = VulkanFramePolicy::HasSubmitFinished(fenceWait, queueIdle);
            }
            if (hasFence) {
                vkDestroyFence(_device, fence, nullptr);
            }
        }

        vkFreeCommandBuffers(_device, pool, 1, &cmd);
        return finished;
    }

    bool VulkanDevice::SubmitSingleTimeCommands(VkCommandBuffer cmd, VkFence& fence) const {
        if (!VulkanSucceeded(vkEndCommandBuffer(cmd), "vkEndCommandBuffer")) {
            return false;
        }
        VkFenceCreateInfo fenceInfo{};
        fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        if (!VulkanSucceeded(vkCreateFence(_device, &fenceInfo, nullptr, &fence), "vkCreateFence")) {
            return false;
        }
        VkSubmitInfo submitInfo{};
        submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submitInfo.commandBufferCount = 1;
        submitInfo.pCommandBuffers = &cmd;
        return VulkanSucceeded(vkQueueSubmit(_graphicsQueue, 1, &submitInfo, fence), "vkQueueSubmit");
    }

}  // namespace BECore
