#pragma once

#include <gtest/gtest.h>

namespace BECore::Tests {

    // ctest shows the entry as skipped when its output holds this text (CMakeLists.txt of this folder): print it only without a driver
    inline constexpr const char* kNoVulkanDriverMessage = "No Vulkan driver on this machine: the case needs one";

}  // namespace BECore::Tests
