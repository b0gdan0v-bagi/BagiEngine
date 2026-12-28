# BagiSdlGpuTests: the tests that need an SDL GPU device, over SdlGpuModule without a window (.claude/rules/tests-module.md, "GPU tests").
# Added by the root CMakeLists.txt with ENGINE_WITH_SDL_GPU.

file(GLOB SDL_GPU_TESTS_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/*.h"
)

# One entry, as BagiVulkanTests: the cases share the machine's GPU, and ctest reads "skipped" and a validation error off the output of the
# whole process. SKIP_REGULAR_EXPRESSION outranks the exit code, so its text is printed only when no driver offers a device
# (SdlGpuTestSupport.h). SDL's Vulkan driver loads the Khronos validation layer itself in debug mode where it is installed. SDL_ASSERT: a
# broken call of the device ends the process instead of waiting in a dialog. The module is linked whole: the texture loader registers
# itself, and no case names it.
be_add_app_tests(BagiSdlGpuTests
    SOURCES ${SDL_GPU_TESTS_SOURCES}
    WHOLE_ARCHIVE SdlGpuModule
    SHARDS 1
    PROPERTIES
        SKIP_REGULAR_EXPRESSION "No SDL GPU device on this machine"
        FAIL_REGULAR_EXPRESSION "Validation Error"
        RESOURCE_LOCK bagi_gpu
        ENVIRONMENT_MODIFICATION "SDL_ASSERT=set:abort"
)
include(${BAGI_ENGINE_DIR}/tests/Common/GpuCases/GpuCases.cmake)
be_add_gpu_cases(BagiSdlGpuTests SdlGpu)
# SDL's Vulkan driver is pointed at the loader next to the executable
be_deploy_vulkan_loader(BagiSdlGpuTests)

# The cases of the block textures cook their pictures; the cook exists on a desktop only, as these tests do
target_link_libraries(BagiSdlGpuTests PRIVATE TextureCookModule)

# The target lists of the docs and the scripts name BagiEngineTests: building it builds this one too
add_dependencies(BagiEngineTests BagiSdlGpuTests)
