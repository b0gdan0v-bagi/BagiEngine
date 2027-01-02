#pragma once

#include <BECore/Renderer/BlockImage.h>
#include <BECore/Types/Containers.h>
#include <BECore/Utils/EnumUtils.h>
#include <EASTL/vector.h>
#include <cstdint>
#include <expected>
#include <vulkan/vulkan.h>

struct SDL_Window;

namespace BECore {

    /// Why there is no device without a window. NoDriver (no Vulkan driver, or one that offers no physical device) is a fact about the machine
    /// and the only answer a GPU test may skip itself on
    CORE_ENUM(VulkanDeviceError, uint8_t, NoDriver, Failed)

    struct VulkanQueueFamilyIndices {
        uint32_t graphicsFamily = UINT32_MAX;
        uint32_t presentFamily = UINT32_MAX;

        bool IsComplete() const {
            return graphicsFamily != UINT32_MAX && presentFamily != UINT32_MAX;
        }
    };

    /**
     * Owns the VkInstance, the chosen VkPhysicalDevice, the VkDevice and its graphics and present queues.
     */
    class VulkanDevice {
    public:
        VulkanDevice() = default;
        ~VulkanDevice() = default;

        // Two steps because the surface needs an existing instance.
        bool InitializeInstance(SDL_Window* window);
        bool InitializeDevice(VkSurfaceKHR surface);

        // The same two steps without a window, for offscreen work: no surface and no swapchain extension, and the present queue is the
        // graphics queue
        [[nodiscard]] std::expected<void, VulkanDeviceError> InitializeHeadlessInstance();
        /// The physical devices of the instance that have a graphics queue, in the loader's order; never empty
        [[nodiscard]] std::expected<Vector<VkPhysicalDevice>, VulkanDeviceError> ListGraphicsDevices() const;
        /// `device` is one of ListGraphicsDevices() of this instance
        [[nodiscard]] std::expected<void, VulkanDeviceError> InitializeHeadlessDevice(VkPhysicalDevice device);

        void Destroy();

        VkInstance GetInstance() const {
            return _instance;
        }
        VkPhysicalDevice GetPhysicalDevice() const {
            return _physicalDevice;
        }
        VkDevice GetDevice() const {
            return _device;
        }
        VkQueue GetGraphicsQueue() const {
            return _graphicsQueue;
        }
        VkQueue GetPresentQueue() const {
            return _presentQueue;
        }

        const VulkanQueueFamilyIndices& GetQueueFamilies() const {
            return _queueFamilies;
        }

        /// Whether the present queue picked by InitializeDevice() can present to @p surface, a later one of the same window
        [[nodiscard]] bool CanPresentTo(VkSurfaceKHR surface) const;

        /// Whether the device samples textures of @p format, with linear filtering. False before there is a device
        [[nodiscard]] bool SamplesBlockFormat(TextureBlockFormat format) const;
        /// Whether the device samples `R16G16B16A16_SFLOAT` textures with linear filtering (what `IRenderer::CreateHdrTexture()` makes). False before there is a device
        [[nodiscard]] bool SamplesHdrFormat() const;
        /// The largest side of a 2D image the device makes (`maxImageDimension2D`); 0 before there is a device
        [[nodiscard]] uint32_t GetMaxImageDimension2D() const;
        /// Whether a render target or a depth texture may be @p width x @p height: an image of that size that a framebuffer takes. False
        /// before there is a device
        [[nodiscard]] bool TakesAttachment(uint32_t width, uint32_t height) const;
        /// The usage an image of @p format that is only filled and sampled needs on this device besides those two (CLAUDE.md of the module,
        /// "Textures"); 0 for most
        [[nodiscard]] VkImageUsageFlags GetSampledImageExtraUsage(VkFormat format) const;
        /// The highest anisotropy level a sampler of the device may ask for, at most kMaxTextureAnisotropy; 1 where the device has no
        /// anisotropy and before there is a device
        [[nodiscard]] uint32_t GetMaxSamplerAnisotropy() const;
        /// The Vulkan format of @p format: sRGB, as every block texture is colour
        [[nodiscard]] static VkFormat ToBlockVkFormat(TextureBlockFormat format);

        /// The bits of a timestamp the graphics queue family writes (`timestampValidBits`); 0: it writes none
        uint32_t GetTimestampValidBits() const;
        /// The nanoseconds of a timestamp tick as the driver says now: it may calibrate the value while the program runs (MoltenVK)
        float ReadTimestampPeriod() const;

        // Memory helper: finds the index of a memory type satisfying both typeFilter and
        // required property flags. Returns UINT32_MAX if not found.
        uint32_t FindMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const;

        // A recording command buffer of the pool, or VK_NULL_HANDLE (logged) when it could not be made or begun
        VkCommandBuffer BeginSingleTimeCommands(VkCommandPool pool) const;
        // Ends and submits `cmd`, waits on a fence of this submit, then frees it. The fence signals after everything submitted earlier on the queue,
        // so the wait covers the frames in flight. True when the work has finished on the GPU, so the caller may free what it read at once;
        // false (logged) when it was not recorded, submitted or finished.
        [[nodiscard]] bool EndSingleTimeCommands(VkCommandPool pool, VkCommandBuffer cmd) const;
        // Ends `cmd` and submits it with a fence made into `fence`, waiting for nothing: `cmd` and all it uses must live until the fence has signaled.
        // False (logged) when nothing was submitted. Both handles are the caller's either way, `fence` null when it was not made.
        [[nodiscard]] bool SubmitSingleTimeCommands(VkCommandBuffer cmd, VkFence& fence) const;

    private:
        // Both add to `required` what the portability rules ask for, so the windowed and the headless start do the same
        VkResult CreateInstance(Span<const char* const> required);
        bool PickPhysicalDevice(VkSurfaceKHR surface);
        bool CreateLogicalDevice(Span<const char* const> required);

        VulkanQueueFamilyIndices FindQueueFamilies(VkPhysicalDevice device, VkSurfaceKHR surface) const;
        bool IsDeviceSuitable(VkPhysicalDevice device, VkSurfaceKHR surface) const;

        VkInstance _instance = VK_NULL_HANDLE;
        VkPhysicalDevice _physicalDevice = VK_NULL_HANDLE;
        VkDevice _device = VK_NULL_HANDLE;
        VkQueue _graphicsQueue = VK_NULL_HANDLE;
        VkQueue _presentQueue = VK_NULL_HANDLE;
        VulkanQueueFamilyIndices _queueFamilies;
        /// What the logical device was made with
        VkPhysicalDeviceFeatures _features{};
    };

}  // namespace BECore
