#pragma once

#include <BECore/Format/Format.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Common/FrameCapture.h>
#include <CoreSdlGpu/SdlGpuRendererBackend.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_log.h>
#include <SDL3/SDL_platform_defines.h>
#include <cstdint>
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

    /// Runs @p body for every driver that offers a device on this machine, with a backend started on it with a back buffer of @p width x
    /// @p height and destroyed after @p body. Skips the case when no driver offers one.
    inline void ForEachSdlGpuBackend(uint32_t width, uint32_t height, FunctionRef<void(SdlGpuRendererBackend& backend, SdlGpuDriver driver)> body) {
        PrepareSdlForGpuTests();
        bool offered = false;
        for (const SdlGpuDriver driver : kSdlGpuDrivers) {
            const char* name = SdlGpuRendererBackend::DriverName(driver);
            const IntrusivePtr<SdlGpuRendererBackend> backend = New<SdlGpuRendererBackend>();
            const std::expected<void, SdlGpuError> started = backend->InitializeOffscreen(width, height, driver);
            if (!started && started.error() == SdlGpuError::NoDriver) {
                SDL_Log("SDL GPU driver %s: not offered on this machine", name);
                continue;
            }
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

}  // namespace BECore::Tests
