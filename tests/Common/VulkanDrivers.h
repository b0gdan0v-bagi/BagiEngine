#pragma once

namespace BECore::Tests {

    /**
     * @brief Keeps the Vulkan drivers of the machine in the process until it ends; the first call does it, the others nothing
     *
     * The loader unloads a driver's library with the last VkInstance, and every GPU case makes and destroys one. On a loaded machine a worker
     * thread of the driver (NVIDIA's and Intel's) may still be on its way out then, and the process dies on it with an access violation. An
     * instance that is never destroyed holds the libraries.
     *
     * @note Windows only; elsewhere, and on a machine without a driver, the call does nothing
     */
    void KeepVulkanDriversLoaded();

}  // namespace BECore::Tests
