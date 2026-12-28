# BagiVulkanTests: the tests that need a Vulkan driver, over VulkanModule without a window (.claude/rules/tests-module.md, "GPU tests").
# Added by the root CMakeLists.txt with ENGINE_WITH_VULKAN.

file(GLOB VULKAN_TESTS_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/*.h"
)

# One entry, and RESOURCE_LOCK bagi_gpu keeps it apart from BagiSdlGpuTests: the cases share the machine's GPU. ctest reads "skipped" and a
# validation error off the output of the whole process.
# SKIP_REGULAR_EXPRESSION outranks the exit code, so its text is the one a case prints only without a driver (VulkanTestSupport.h).
# The Khronos validation layer reports on stdout; the loader ignores the variable where the layer is not installed.
be_add_app_tests(BagiVulkanTests
    SOURCES ${VULKAN_TESTS_SOURCES}
    LINK VulkanModule
    SHARDS 1
    PROPERTIES
        SKIP_REGULAR_EXPRESSION "No Vulkan driver on this machine"
        FAIL_REGULAR_EXPRESSION "Validation Error"
        RESOURCE_LOCK bagi_gpu
        ENVIRONMENT_MODIFICATION "VK_INSTANCE_LAYERS=set:VK_LAYER_KHRONOS_validation"
)
include(${BAGI_ENGINE_DIR}/tests/Common/GpuCases/GpuCases.cmake)
be_add_gpu_cases(BagiVulkanTests VulkanGpu)
be_deploy_vulkan_loader(BagiVulkanTests)

# The cases of the block textures cook their pictures; the cook exists on a desktop only, as these tests do
target_link_libraries(BagiVulkanTests PRIVATE TextureCookModule)

# The target lists of the docs and the scripts name BagiEngineTests: building it builds this one too
add_dependencies(BagiEngineTests BagiVulkanTests)
