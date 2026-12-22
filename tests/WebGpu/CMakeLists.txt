# BagiWebGpuTests: the tests of WebGpuModule in a page (../Common/WebTestPage.cmake). Added by the root CMakeLists.txt with
# ENGINE_WEB_GPU_TESTS.

include(${BAGI_ENGINE_DIR}/tests/Common/WebTestPage.cmake)
be_add_web_test_page(BagiWebGpuTests WebGpuModule)

# The browser answers a read-back from its own loop: with Asyncify a case sleeps until it did (IRenderer::WaitIdle()). The device is
# asked for before main(), as in every page
target_link_options(BagiWebGpuTests PRIVATE
    -sASYNCIFY
    -sASYNCIFY_STACK_SIZE=65536
    "SHELL:--pre-js \"${BE_WEB_WEBGPU_DEVICE_JS}\""
)
set_property(TARGET BagiWebGpuTests APPEND PROPERTY LINK_DEPENDS "${BE_WEB_WEBGPU_DEVICE_JS}")
