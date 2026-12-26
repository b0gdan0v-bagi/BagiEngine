#pragma once

namespace BECore::Tests {

    /**
     * @brief Keeps the Vulkan drivers of the machine in the process until it ends; the first call does it, the others nothing
     *
     * Every GPU case makes and destroys an instance, and under load these processes died on threads without a frame of the engine: in the
     * libraries of the NVIDIA and Intel drivers, or at an address of no module. The most likely cause is a library unloaded, or a driver taken
     * down, under its own thread: Intel's was seen to go with the last instance. With one that is never destroyed, 72 runs under load had no
     * crash, against 4 in 64 without it.
     *
     * @note Windows only; elsewhere, and on a machine without a driver, the call does nothing
     */
    void KeepVulkanDriversLoaded();

}  // namespace BECore::Tests
