# The shader build steps the GPU backends share: slangc, and the embedding of what a compiler wrote into a header
# (.claude/rules/cmake-rules.md, "Shaders"). Included by cmake/BagiEngine.cmake before the backend modules; functions only.
include_guard(GLOBAL)

# be_find_slangc(<out var>)
# slangc of VULKAN_SDK, else of PATH. A configure error without either.
function(be_find_slangc OUT_VAR)
    if(WIN32 AND VULKAN_SDK AND EXISTS "${VULKAN_SDK}/Bin/slangc.exe")
        set(_SLANGC "${VULKAN_SDK}/Bin/slangc.exe")
    elseif(UNIX AND VULKAN_SDK AND EXISTS "${VULKAN_SDK}/bin/slangc")
        set(_SLANGC "${VULKAN_SDK}/bin/slangc")
    else()
        # Do not pre-set _SLANGC to "": find_program() treats an already set variable as "found" and skips the search
        find_program(_SLANGC slangc)
    endif()

    if(NOT _SLANGC)
        message(FATAL_ERROR
            "slangc not found. Set VULKAN_SDK to your Vulkan SDK installation "
            "(a current SDK carries slangc) or ensure slangc is on the system PATH.")
    endif()
    set(${OUT_VAR} "${_SLANGC}" PARENT_SCOPE)
endfunction()

# be_compile_slang(<spirv|metal> SOURCE <file.slang> ENTRY <name> OUTPUT <file> [PROFILE <spirv profile>] [DEFINES <macro>...]
#                  [DEPENDS <file>...])
# One entry point of a .slang file, which says its stage itself ([shader("...")]). The step tracks SOURCE alone: a file it includes goes
# into DEPENDS. In SPIR-V the entry point is called "main", in the Metal source it keeps its name. PROFILE, spirv_1_3 without it, is the
# newest SPIR-V the device that gets the code takes.
function(be_compile_slang FORM)
    cmake_parse_arguments(ARG "" "SOURCE;ENTRY;OUTPUT;PROFILE" "DEFINES;DEPENDS" ${ARGN})
    if(NOT ARG_PROFILE)
        set(ARG_PROFILE spirv_1_3)
    endif()
    if(FORM STREQUAL "spirv")
        set(_TARGET_ARGS -target spirv -profile ${ARG_PROFILE})
        if(ARG_PROFILE STREQUAL "spirv_1_0")
            # slangc calls this version too old: it is the one asked for
            list(APPEND _TARGET_ARGS -warnings-disable 50011)
        endif()
    elseif(FORM STREQUAL "metal")
        set(_TARGET_ARGS -target metal)
    else()
        message(FATAL_ERROR "be_compile_slang: the form is spirv or metal, not '${FORM}'")
    endif()
    set(_DEFINES "")
    foreach(_DEFINE IN LISTS ARG_DEFINES)
        list(APPEND _DEFINES "-D${_DEFINE}")
    endforeach()

    be_find_slangc(_SLANGC_PATH)
    get_filename_component(_SOURCE_NAME "${ARG_SOURCE}" NAME)
    get_filename_component(_OUTPUT_NAME "${ARG_OUTPUT}" NAME)
    add_custom_command(
        OUTPUT "${ARG_OUTPUT}"
        COMMAND "${_SLANGC_PATH}" "${ARG_SOURCE}" ${_TARGET_ARGS} -matrix-layout-column-major ${_DEFINES}
            -entry ${ARG_ENTRY} -o "${ARG_OUTPUT}"
        DEPENDS "${ARG_SOURCE}" ${ARG_DEPENDS}
        COMMENT "Compiling ${_SOURCE_NAME} (${ARG_ENTRY}) -> ${_OUTPUT_NAME}"
        VERBATIM
    )
endfunction()

# be_embed_shader(<spirv|metal> <input> <header> <variable>)
# The header declares <variable> and <variable>Size, the bytes of the code: SPIR-V as an array of uint32_t, Metal source as the bytes of a
# text closed by a zero that <variable>Size does not count.
function(be_embed_shader FORM INPUT HEADER VAR_NAME)
    if(FORM STREQUAL "spirv")
        set(_SCRIPT "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpvToHeader.cmake")
    elseif(FORM STREQUAL "metal")
        set(_SCRIPT "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/TextToHeader.cmake")
    else()
        message(FATAL_ERROR "be_embed_shader: the form is spirv or metal, not '${FORM}'")
    endif()
    get_filename_component(_HEADER_NAME "${HEADER}" NAME)
    add_custom_command(
        OUTPUT "${HEADER}"
        COMMAND "${CMAKE_COMMAND}"
            "-DINPUT=${INPUT}"
            "-DOUTPUT=${HEADER}"
            "-DVAR_NAME=${VAR_NAME}"
            -P "${_SCRIPT}"
        DEPENDS "${INPUT}" "${_SCRIPT}"
        COMMENT "Generating ${_HEADER_NAME}"
        VERBATIM
    )
endfunction()
