#pragma once

#include <BECore/Format/Format.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Common/DriverPresence.h>
#include <Common/EngineEnvironment.h>
#include <Common/FrameCapture.h>
#include <Common/VulkanDrivers.h>
#include <CoreSdlGpu/SdlGpuRendererBackend.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_log.h>
#include <SDL3/SDL_platform_defines.h>
#include <cstdint>
#include <cstring>
#include <expected>
#include <gtest/gtest.h>

namespace BECore::Tests {

    // ctest shows the entry as skipped when its output holds this text (CMakeLists.txt of this folder): print it only without a device
    inline constexpr const char* kNoSdlGpuDeviceMessage = "No SDL GPU device on this machine: the case needs one";

    // The drivers the shader forms of the build serve on this system
#if defined(SDL_PLATFORM_APPLE)
    inline constexpr Array<SdlGpuDriver, 2> kSdlGpuDrivers{SdlGpuDriver::Metal, SdlGpuDriver::Vulkan};
    inline constexpr const char* kDeployedVulkanLoader = "libvulkan.1.dylib";
#else
    inline constexpr Array<SdlGpuDriver, 1> kSdlGpuDrivers{SdlGpuDriver::Vulkan};
    inline constexpr const char* kDeployedVulkanLoader = "vulkan-1.dll";
#endif

    /// What SDL needs to be told before a device is asked for. A variable of the environment wins over each
    inline void PrepareSdlForGpuTests() {
        // The shaders come from the library, which finds config/shaders through the file system of the services
        EngineEnvironment::EnsureCoreServices();
        KeepVulkanDriversLoaded();
        // A run by hand aborts on a failed assert, as the ctest entry does, instead of waiting in a dialog
        SDL_SetHint(SDL_HINT_ASSERT, "abort");
        // SDL then says which driver and device it made
        SDL_SetLogPriority(SDL_LOG_CATEGORY_GPU, SDL_LOG_PRIORITY_INFO);
        // SDL does not look next to the executable for the Vulkan loader the build put there (be_deploy_vulkan_loader)
        if (const char* folder = SDL_GetBasePath()) {
            const String loader = Format("{}{}", folder, kDeployedVulkanLoader);
            if (SDL_GetPathInfo(loader.c_str(), nullptr)) {
                SDL_SetHint(SDL_HINT_VULKAN_LIBRARY, loader.c_str());
            }
        }
    }

    /// What this process knows of @p driver
    inline DriverPresence& SdlGpuDriverPresence(SdlGpuDriver driver) {
        static DriverPresence metal;
        static DriverPresence vulkan;
        return driver == SdlGpuDriver::Metal ? metal : vulkan;
    }

    /// Runs @p body for every driver that offers a device on this machine, with a backend started on it with a back buffer of @p width x
    /// @p height (in SDL's debug mode unless @p debugMode is false) and destroyed after @p body. Skips the case when no driver offers one.
    inline void ForEachSdlGpuBackend(uint32_t width, uint32_t height, FunctionRef<void(SdlGpuRendererBackend& backend, SdlGpuDriver driver)> body, bool debugMode = true) {
        PrepareSdlForGpuTests();
        bool offered = false;
        for (const SdlGpuDriver driver : kSdlGpuDrivers) {
            const char* name = SdlGpuRendererBackend::DriverName(driver);
            const IntrusivePtr<SdlGpuRendererBackend> backend = New<SdlGpuRendererBackend>();
            const std::expected<void, SdlGpuError> started = backend->InitializeOffscreen(width, height, driver, debugMode);
            if (!started && started.error() == SdlGpuError::NoDriver) {
                if (SdlGpuDriverPresence(driver).MayBeAbsent(name)) {
                    SDL_Log("SDL GPU driver %s: not offered on this machine", name);
                } else {
                    // Failed above: no skip on top of it
                    offered = true;
                }
                continue;
            }
            SdlGpuDriverPresence(driver).MarkSeen();
            offered = true;
            SCOPED_TRACE(::testing::Message() << "SDL GPU driver " << name);
            if (started) {
                SDL_Log("SDL GPU driver under test: %s", backend->GetDriverName());
                body(*backend, driver);
            } else {
                ADD_FAILURE() << "the backend did not start";
            }
            backend->Destroy();
        }
        if (!offered) {
            GTEST_SKIP() << kNoSdlGpuDeviceMessage;
        }
    }

    /// The pixels of a render target of @p backend as the submitted frames left it. A failure of the case and an empty image when there are none
    inline PixelBuffer ReadSdlGpuTarget(SdlGpuRendererBackend& backend, IRenderTarget& target) {
        SDL_GPUDevice* device = backend.GetSdlDevice();
        PixelBuffer image;
        image.width = target.GetWidth();
        image.height = target.GetHeight();
        image.rgba.resize(static_cast<size_t>(image.width) * image.height * kPixelChannels);

        SDL_GPUTransferBufferCreateInfo info{};
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
        info.size = static_cast<Uint32>(image.rgba.size());
        SDL_GPUTransferBuffer* readback = SDL_CreateGPUTransferBuffer(device, &info);
        SDL_GPUCommandBuffer* commands = readback ? SDL_AcquireGPUCommandBuffer(device) : nullptr;
        SDL_GPUFence* fence = nullptr;
        if (SDL_GPUCopyPass* pass = commands ? SDL_BeginGPUCopyPass(commands) : nullptr) {
            SDL_GPUTextureRegion source{};
            source.texture = static_cast<const SdlGpuRenderTarget&>(target).GetSdlTexture();
            source.w = image.width;
            source.h = image.height;
            source.d = 1;
            SDL_GPUTextureTransferInfo destination{};
            destination.transfer_buffer = readback;
            SDL_DownloadFromGPUTexture(pass, &source, &destination);
            SDL_EndGPUCopyPass(pass);
            fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
        }
        const void* mapped = fence && SDL_WaitForGPUFences(device, true, &fence, 1) ? SDL_MapGPUTransferBuffer(device, readback, false) : nullptr;
        if (mapped) {
            std::memcpy(image.rgba.data(), mapped, image.rgba.size());
            SDL_UnmapGPUTransferBuffer(device, readback);
        } else {
            ADD_FAILURE() << "the target cannot be read back: " << SDL_GetError();
            image = {};
        }
        if (fence) {
            SDL_ReleaseGPUFence(device, fence);
        }
        if (readback) {
            SDL_ReleaseGPUTransferBuffer(device, readback);
        }
        return image;
    }

}  // namespace BECore::Tests
