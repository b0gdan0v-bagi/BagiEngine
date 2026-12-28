# BagiWebGpuTests: the tests of WebGpuModule in a page (../Common/WebTestPage.cmake). Added by the root CMakeLists.txt with
# ENGINE_WEB_GPU_TESTS.

include(${BAGI_ENGINE_DIR}/tests/Common/WebTestPage.cmake)
be_add_web_test_page(BagiWebGpuTests WebGpuModule)
include(${BAGI_ENGINE_DIR}/tests/Common/GpuCases/GpuCases.cmake)
be_add_gpu_cases(BagiWebGpuTests WebGpu)
be_add_gpu_page_cases(BagiWebGpuTests)

# The browser answers a read-back from its own loop: with Asyncify a case sleeps until it did (IRenderer::WaitIdle()). The device is
# asked for before main(), as in every page
target_link_options(BagiWebGpuTests PRIVATE
    -sASYNCIFY
    -sASYNCIFY_STACK_SIZE=65536
    "SHELL:--pre-js \"${BE_WEB_WEBGPU_DEVICE_JS}\""
)
set_property(TARGET BagiWebGpuTests APPEND PROPERTY LINK_DEPENDS "${BE_WEB_WEBGPU_DEVICE_JS}")

# The model of the skinning case that draws one from its file
set(_SAMPLE_MODEL "${BAGI_ENGINE_DIR}/tests/BECore/ModelData/sample_rig.glb")
target_link_options(BagiWebGpuTests PRIVATE "SHELL:--preload-file \"${_SAMPLE_MODEL}@/model/sample_rig.glb\"")
set_property(TARGET BagiWebGpuTests APPEND PROPERTY LINK_DEPENDS "${_SAMPLE_MODEL}")

# The pictures with cooked files of BagiWebGlTests (../WebGl/CMakeLists.txt says how they are made)
set(_COOKED_SAMPLE_DIR "${BAGI_ENGINE_DIR}/tests/WebGl/CookedSample/assets")
target_link_options(BagiWebGpuTests PRIVATE "SHELL:--preload-file \"${_COOKED_SAMPLE_DIR}@/cooked_sample\"")
file(GLOB _COOKED_SAMPLE CONFIGURE_DEPENDS "${_COOKED_SAMPLE_DIR}/*")
set_property(TARGET BagiWebGpuTests APPEND PROPERTY LINK_DEPENDS ${_COOKED_SAMPLE})
