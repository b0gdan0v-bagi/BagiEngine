# The shader build steps the GPU backends share: slangc, spirv-cross, and the embedding of what a compiler wrote into a header
# (.claude/rules/cmake-rules.md, "Shaders"). Included by cmake/BagiEngine.cmake before the backend modules; functions only.
include_guard(GLOBAL)

# be_find_shader_tool(<out var> <name>)
# <name> (slangc, spirv-cross) of VULKAN_SDK, else of PATH. A configure error without either. The tool runs on the build machine, so a cross
# toolchain (Emscripten, the NDK), which searches its sysroot alone, is told not to.
function(be_find_shader_tool OUT_VAR NAME)
    if(CMAKE_HOST_WIN32 AND VULKAN_SDK AND EXISTS "${VULKAN_SDK}/Bin/${NAME}.exe")
        set(_TOOL "${VULKAN_SDK}/Bin/${NAME}.exe")
    elseif(NOT CMAKE_HOST_WIN32 AND VULKAN_SDK AND EXISTS "${VULKAN_SDK}/bin/${NAME}")
        set(_TOOL "${VULKAN_SDK}/bin/${NAME}")
    else()
        # A cache variable per tool: find_program() takes a variable that is set for "found" and skips the search
        string(MAKE_C_IDENTIFIER "BE_SHADER_TOOL_${NAME}" _CACHE_VAR)
        find_program(${_CACHE_VAR} ${NAME} NO_CMAKE_FIND_ROOT_PATH)
        set(_TOOL "${${_CACHE_VAR}}")
    endif()

    if(NOT _TOOL)
        message(FATAL_ERROR
            "${NAME} not found. Set VULKAN_SDK to your Vulkan SDK installation "
            "(a current SDK carries ${NAME}) or ensure ${NAME} is on the system PATH.")
    endif()
    set(${OUT_VAR} "${_TOOL}" PARENT_SCOPE)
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

    be_find_shader_tool(_SLANGC_PATH slangc)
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

# be_translate_glsl_es(<vert|frag> <input.spv> <output.glsl>)
# The SPIR-V of one stage as GLSL ES 3.00 (WebGL 2). Clip space becomes GL's: depth -w to w, and Y turned over, so that row 0 of a framebuffer
# is the top of the picture, as in an uploaded texture. ES 3.00 matches what one stage hands the next by name, which slangc derives from the
# stage, so both sides are renamed by location.
# Two traps, neither of them an error of spirv-cross: it writes a storage buffer as a `buffer` block, which ES 3.00 lacks and only the
# browser's compiler refuses; and it multiplies a matrix of a push constant the wrong way round, which only pixels show. So the input has no
# push constant (BAGI_UNIFORM_DRAW, ShaderBindings.slangh).
function(be_translate_glsl_es STAGE INPUT OUTPUT)
    if(STAGE STREQUAL "vert")
        set(_SIDE out)
    elseif(STAGE STREQUAL "frag")
        set(_SIDE in)
    else()
        message(FATAL_ERROR "be_translate_glsl_es: the stage is vert or frag, not '${STAGE}'")
    endif()
    set(_VARYINGS "")
    foreach(_LOCATION RANGE 15)
        list(APPEND _VARYINGS --rename-interface-variable ${_SIDE} ${_LOCATION} bagiVarying${_LOCATION})
    endforeach()

    be_find_shader_tool(_SPIRV_CROSS_PATH spirv-cross)
    get_filename_component(_OUTPUT_NAME "${OUTPUT}" NAME)
    add_custom_command(
        OUTPUT "${OUTPUT}"
        COMMAND "${_SPIRV_CROSS_PATH}" "${INPUT}" --es --version 300 --flip-vert-y --fixup-clipspace
            ${_VARYINGS} --output "${OUTPUT}"
        DEPENDS "${INPUT}"
        COMMENT "Translating ${_OUTPUT_NAME}"
        VERBATIM
    )
endfunction()

# be_embed_shader(<spirv|metal|glsl> <input> <header> <variable>)
# The header declares <variable> and <variable>Size, the bytes of the code: SPIR-V as an array of uint32_t, a source (Metal, GLSL) as the
# bytes of a text closed by a zero that <variable>Size does not count.
function(be_embed_shader FORM INPUT HEADER VAR_NAME)
    if(FORM STREQUAL "spirv")
        set(_SCRIPT "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpvToHeader.cmake")
    elseif(FORM STREQUAL "metal" OR FORM STREQUAL "glsl")
        set(_SCRIPT "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/TextToHeader.cmake")
    else()
        message(FATAL_ERROR "be_embed_shader: the form is spirv, metal or glsl, not '${FORM}'")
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
