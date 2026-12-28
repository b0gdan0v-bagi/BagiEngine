# BagiWebGlTests: the tests of WebGlModule in a page (../Common/WebTestPage.cmake). Added by the root CMakeLists.txt with
# ENGINE_WEB_GL_TESTS.

include(${BAGI_ENGINE_DIR}/tests/Common/WebTestPage.cmake)
be_add_web_test_page(BagiWebGlTests WebGlModule)
include(${BAGI_ENGINE_DIR}/tests/Common/GpuCases/GpuCases.cmake)
be_add_gpu_cases(BagiWebGlTests WebGl)
be_add_gpu_page_cases(BagiWebGlTests)

target_link_options(BagiWebGlTests PRIVATE -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2)

# The model of the skinning case that draws one from its file, at a path of the page: a host path with a drive letter names nothing there
set(_SAMPLE_MODEL "${BAGI_ENGINE_DIR}/tests/BECore/ModelData/sample_rig.glb")
string(REPLACE "@" "@@" _SAMPLE_SOURCE "${_SAMPLE_MODEL}")
target_link_options(BagiWebGlTests PRIVATE "SHELL:--preload-file \"${_SAMPLE_SOURCE}@/model/sample_rig.glb\"")
set_property(TARGET BagiWebGlTests APPEND PROPERTY LINK_DEPENDS "${_SAMPLE_MODEL}")

# Pictures with their cooked files beside them, since a page has no encoder. After a change of the cooked format (kTextureCookVersion):
# BagiTextureCook tests/WebGl/CookedSample
target_link_options(BagiWebGlTests PRIVATE "SHELL:--preload-file \"${CMAKE_CURRENT_SOURCE_DIR}/CookedSample/assets@/cooked_sample\"")
file(GLOB _COOKED_SAMPLE CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/CookedSample/assets/*")
set_property(TARGET BagiWebGlTests APPEND PROPERTY LINK_DEPENDS ${_COOKED_SAMPLE})
