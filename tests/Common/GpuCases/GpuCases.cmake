# be_add_gpu_cases(<target> <prefix>): compiles the cases every GPU backend must give (the .cpp files beside this one) into <target>,
# whose suites are then <prefix><Topic>Test. The target implements GpuTestBackend.h.
function(be_add_gpu_cases TARGET_NAME SUITE_PREFIX)
    file(GLOB _CASES "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/*.cpp")
    target_sources(${TARGET_NAME} PRIVATE ${_CASES})
    source_group("GpuCases" FILES ${_CASES})
    target_compile_definitions(${TARGET_NAME} PRIVATE BE_GPU_SUITE_PREFIX=${SUITE_PREFIX})
endfunction()

# be_add_gpu_page_cases(<target>): compiles the cases only the two pages can give (../GpuPageCases/*.cpp) into <target>, after
# be_add_gpu_cases(). The target also implements GpuPageTestBackend.h.
function(be_add_gpu_page_cases TARGET_NAME)
    file(GLOB _CASES "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../GpuPageCases/*.cpp")
    target_sources(${TARGET_NAME} PRIVATE ${_CASES})
    source_group("GpuPageCases" FILES ${_CASES})
endfunction()
