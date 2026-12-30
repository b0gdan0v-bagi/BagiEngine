#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <vulkan/vulkan.h>

/**
 * The decisions around a swapchain as pure functions: what a Vulkan result means, when the swapchain has to be
 * rebuilt, which extent, surface format and image usage to ask for, whether an image can be captured, how ImGui's colours meet the swapchain.
 * Header only and free of any Vulkan call, so a test checks them without a device (`tests/BECore/VulkanSwapchainPolicyTest.cpp`).
 */
namespace BECore::VulkanSwapchainPolicy {

    /// The channel a captured pixel of 8-bit channels starts with
    CORE_ENUM(CaptureOrder, uint8_t, Rgba, Bgra)

    /// What the result of vkAcquireNextImageKHR / vkQueuePresentKHR means for the frame:
    /// Ok (success), Suboptimal (the call worked but the swapchain no longer matches the surface; recreate soon),
    /// OutOfDate (the swapchain cannot be used any more; recreate it now), SurfaceLost (no swapchain can be made for the
    /// surface any more), DeviceLost (terminal), Failed (any other error: out of memory, ...)
    CORE_ENUM(SwapchainStatus, uint8_t, Ok, Suboptimal, OutOfDate, SurfaceLost, DeviceLost, Failed)

    /// What VulkanSwapchain::Recreate did:
    /// Done (the swapchain, image views and framebuffers are new), ZeroExtent (the size is zero, minimized: nothing
    /// was touched), SurfaceLost (the surface has to be made again first), Failed (a Vulkan call failed or the surface
    /// no longer offers the format of the render pass; logged)
    CORE_ENUM(SwapchainRecreateResult, uint8_t, Done, ZeroExtent, SurfaceLost, Failed)

    /// Where ImGui's vertex colours go: Direct (the swapchain is not sRGB, the colours are written as they are, the
    /// stock shader), Linearize (the swapchain is sRGB, the vertex shader turns the colours into linear values)
    CORE_ENUM(ImGuiColorMode, uint8_t, Direct, Linearize)

    /// Where a swapchain status comes from: the result of vkAcquireNextImageKHR or of vkQueuePresentKHR
    CORE_ENUM(SwapchainStage, uint8_t, Acquire, Present)

    /// What the frame does about a status (ActionAfter):
    /// Proceed (nothing to do), ProceedAndRecreateLater (the frame goes on, the swapchain is rebuilt before the next
    /// one), RecreateAndRetry (rebuild now and acquire again; the frame has not begun), RemakeSurface (the surface and
    /// the swapchain are made again before the next frame), DeviceLost (no frame is drawn from now on), Fail (log, skip
    /// the frame)
    CORE_ENUM(SwapchainAction, uint8_t, Proceed, ProceedAndRecreateLater, RecreateAndRetry, RemakeSurface, DeviceLost, Fail)

    /// The one place that turns a VkResult of acquire or present into a SwapchainStatus
    [[nodiscard]] constexpr SwapchainStatus ClassifyResult(VkResult result) {
        switch (result) {
            case VK_SUCCESS:
                return SwapchainStatus::Ok;
            case VK_SUBOPTIMAL_KHR:
                return SwapchainStatus::Suboptimal;
            case VK_ERROR_OUT_OF_DATE_KHR:
                return SwapchainStatus::OutOfDate;
            case VK_ERROR_SURFACE_LOST_KHR:
                return SwapchainStatus::SurfaceLost;
            case VK_ERROR_DEVICE_LOST:
                return SwapchainStatus::DeviceLost;
            default:
                return SwapchainStatus::Failed;
        }
    }

    /// What a failed query of the surface means for a recreated swapchain
    [[nodiscard]] constexpr SwapchainRecreateResult RecreateFailureOf(VkResult result) {
        return result == VK_ERROR_SURFACE_LOST_KHR ? SwapchainRecreateResult::SurfaceLost : SwapchainRecreateResult::Failed;
    }

    /// A window of zero pixels (minimized) has no surface to draw into
    [[nodiscard]] constexpr bool IsMinimized(int pixelWidth, int pixelHeight) {
        return pixelWidth <= 0 || pixelHeight <= 0;
    }

    /// What to do about the status of an acquire or a present. A suboptimal acquire still signaled its semaphore, so
    /// the frame must go on and be submitted; an out-of-date acquire signaled nothing, so the frame has not begun and
    /// the swapchain is rebuilt at once; a present that is out of date or suboptimal comes after the submit, so the
    /// rebuild waits for the next frame.
    [[nodiscard]] constexpr SwapchainAction ActionAfter(SwapchainStage stage, SwapchainStatus status) {
        switch (status) {
            case SwapchainStatus::Ok:
                return SwapchainAction::Proceed;
            case SwapchainStatus::Suboptimal:
                return SwapchainAction::ProceedAndRecreateLater;
            case SwapchainStatus::OutOfDate:
                return stage == SwapchainStage::Acquire ? SwapchainAction::RecreateAndRetry : SwapchainAction::ProceedAndRecreateLater;
            case SwapchainStatus::SurfaceLost:
                return SwapchainAction::RemakeSurface;
            case SwapchainStatus::DeviceLost:
                return SwapchainAction::DeviceLost;
            default:
                return SwapchainAction::Fail;
        }
    }

    /// Whether the action after an acquire or a present marks the swapchain for a rebuild. A failed present does: its image stays
    /// acquired and its wait semaphore may stay signaled, and only a rebuild releases both. A failed acquire gave neither.
    [[nodiscard]] constexpr bool MarksSwapchainDirty(SwapchainStage stage, SwapchainAction action) {
        switch (action) {
            case SwapchainAction::ProceedAndRecreateLater:
            case SwapchainAction::RecreateAndRetry:
            case SwapchainAction::RemakeSurface:
                return true;
            case SwapchainAction::Fail:
                return stage == SwapchainStage::Present;
            default:
                return false;
        }
    }

    /// True when the swapchain must be rebuilt before the next frame: the window's pixel size differs from
    /// `requested`, or something (a window event, a suboptimal result) marked it dirty. Never while minimized:
    /// there is nothing to build. `requested` is the pixel size the swapchain was last created for, not the extent the
    /// surface gave back: a surface may report another fixed extent (a driver that lags behind a drag, a rounded
    /// fractional scale), and comparing with that would rebuild the swapchain on every frame.
    [[nodiscard]] constexpr bool NeedsRecreate(VkExtent2D requested, int pixelWidth, int pixelHeight, bool dirty) {
        if (IsMinimized(pixelWidth, pixelHeight)) {
            return false;
        }
        return dirty || requested.width != static_cast<uint32_t>(pixelWidth) || requested.height != static_cast<uint32_t>(pixelHeight);
    }

    /// No swapchain may have such an extent: a minimized window's surface reports one
    [[nodiscard]] constexpr bool IsZeroExtent(VkExtent2D extent) {
        return extent.width == 0 || extent.height == 0;
    }

    /// The surface decides when it reports a fixed current extent; otherwise (UINT32_MAX) the pixel size of the
    /// window, clamped to what the surface allows
    [[nodiscard]] constexpr VkExtent2D ChooseExtent(const VkSurfaceCapabilitiesKHR& caps, int pixelWidth, int pixelHeight) {
        if (caps.currentExtent.width != std::numeric_limits<uint32_t>::max()) {
            return caps.currentExtent;
        }
        VkExtent2D extent{static_cast<uint32_t>(std::max(pixelWidth, 0)), static_cast<uint32_t>(std::max(pixelHeight, 0))};
        extent.width = std::clamp(extent.width, caps.minImageExtent.width, caps.maxImageExtent.width);
        extent.height = std::clamp(extent.height, caps.minImageExtent.height, caps.maxImageExtent.height);
        return extent;
    }

    /// The format to create the swapchain with. `keep` is the format of the swapchain being replaced: the render
    /// pass and the pipelines were built for it, so it is taken whenever the surface still offers it (with the sRGB
    /// non-linear color space). Otherwise BGRA8 sRGB, otherwise the first one. Empty for an empty list.
    [[nodiscard]] constexpr Optional<VkSurfaceFormatKHR> ChooseSurfaceFormat(Span<const VkSurfaceFormatKHR> formats, Optional<VkFormat> keep = std::nullopt) {
        if (keep) {
            for (const VkSurfaceFormatKHR& f : formats) {
                if (f.format == *keep && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                    return f;
                }
            }
        }
        for (const VkSurfaceFormatKHR& f : formats) {
            if (f.format == VK_FORMAT_B8G8R8A8_SRGB && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                return f;
            }
        }
        if (formats.empty()) {
            return std::nullopt;
        }
        return formats.front();
    }

    /// True for the formats whose attachment encodes linear values to sRGB on write (and whose sampler decodes on
    /// read): the `*_SRGB` formats a swapchain can have
    [[nodiscard]] constexpr bool IsSrgbFormat(VkFormat format) {
        switch (format) {
            case VK_FORMAT_B8G8R8A8_SRGB:
            case VK_FORMAT_R8G8B8A8_SRGB:
            case VK_FORMAT_A8B8G8R8_SRGB_PACK32:
            case VK_FORMAT_R8G8B8_SRGB:
            case VK_FORMAT_B8G8R8_SRGB:
                return true;
            default:
                return false;
        }
    }

    /// The linear value of an sRGB channel (0..1), by the exact transfer function the shaders use (`ToTarget`): what
    /// the backend hands an sRGB attachment for a colour that is computed on the CPU, the clear colour
    [[nodiscard]] inline float SrgbToLinear(float channel) {
        constexpr float kLinearSegment = 0.04045f;
        constexpr float kLinearSlope = 12.92f;
        constexpr float kOffset = 0.055f;
        constexpr float kGamma = 2.4f;
        return channel <= kLinearSegment ? channel / kLinearSlope : std::pow((channel + kOffset) / (1.0f + kOffset), kGamma);
    }

    /// The name of a present mode for the log line of a swapchain: what the display wait of a frame depends on
    /// (FIFO and FIFO_RELAXED wait for the vertical blank, MAILBOX and IMMEDIATE do not). Any other value is "other".
    [[nodiscard]] constexpr StringView PresentModeName(VkPresentModeKHR mode) {
        switch (mode) {
            case VK_PRESENT_MODE_FIFO_KHR:
                return "FIFO";
            case VK_PRESENT_MODE_MAILBOX_KHR:
                return "MAILBOX";
            case VK_PRESENT_MODE_IMMEDIATE_KHR:
                return "IMMEDIATE";
            case VK_PRESENT_MODE_FIFO_RELAXED_KHR:
                return "FIFO_RELAXED";
            default:
                return "other";
        }
    }

    /// The present mode of a swapchain. Not uncapped: FIFO (always offered), the one that paces the loop by the display; MAILBOX
    /// would draw frames nobody sees. Uncapped (a benchmark that must not wait for the display): IMMEDIATE, else MAILBOX, else FIFO.
    [[nodiscard]] constexpr VkPresentModeKHR ChoosePresentMode(Span<const VkPresentModeKHR> modes, bool uncapped) {
        const auto offers = [&modes](VkPresentModeKHR wanted) { return std::find(modes.begin(), modes.end(), wanted) != modes.end(); };
        if (!uncapped) {
            return VK_PRESENT_MODE_FIFO_KHR;
        }
        if (offers(VK_PRESENT_MODE_IMMEDIATE_KHR)) {
            return VK_PRESENT_MODE_IMMEDIATE_KHR;
        }
        return offers(VK_PRESENT_MODE_MAILBOX_KHR) ? VK_PRESENT_MODE_MAILBOX_KHR : VK_PRESENT_MODE_FIFO_KHR;
    }

    /// The usage of the images of a swapchain: a colour attachment, and the source of a copy (what a capture needs) where the surface
    /// offers that in @p supported
    [[nodiscard]] constexpr VkImageUsageFlags ChooseImageUsage(VkImageUsageFlags supported) {
        return VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (supported & VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    }

    /// How the pixels of an image made with @p usage in @p format are read back, or why the image cannot be captured
    [[nodiscard]] constexpr std::expected<CaptureOrder, StringView> ChooseCaptureOrder(VkImageUsageFlags usage, VkFormat format) {
        if ((usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) == 0) {
            return std::unexpected(StringView("the window surface does not let its images be copied, so there is no capture"));
        }
        switch (format) {
            case VK_FORMAT_B8G8R8A8_SRGB:
            case VK_FORMAT_B8G8R8A8_UNORM:
                return CaptureOrder::Bgra;
            case VK_FORMAT_R8G8B8A8_SRGB:
            case VK_FORMAT_R8G8B8A8_UNORM:
                return CaptureOrder::Rgba;
            default:
                return std::unexpected(StringView("the format of the window surface is not 8-bit BGRA or RGBA, so there is no capture"));
        }
    }

    /// ImGui's vertex colours are sRGB values and an sRGB attachment encodes what it is given, so Linearize turns them
    /// linear first; a swapchain that is not sRGB takes them as they are.
    [[nodiscard]] constexpr ImGuiColorMode ChooseImGuiColorMode(VkFormat mainSwapchainFormat) {
        return IsSrgbFormat(mainSwapchainFormat) ? ImGuiColorMode::Linearize : ImGuiColorMode::Direct;
    }

    /// The format the swapchains of ImGui's secondary (floating) windows must ask for. The backend builds one
    /// shader pair for the main window and for them, so they must end in the same colour pipeline: sRGB when the
    /// vertex shader linearizes, otherwise UNORM, the format the backend picks by itself.
    [[nodiscard]] constexpr VkFormat ImGuiViewportFormat(ImGuiColorMode mode) {
        return mode == ImGuiColorMode::Linearize ? VK_FORMAT_B8G8R8A8_SRGB : VK_FORMAT_B8G8R8A8_UNORM;
    }

}  // namespace BECore::VulkanSwapchainPolicy
