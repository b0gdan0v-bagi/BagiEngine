# =============================================================================
# Android: what a game executable becomes on a phone (be_add_game_executable calls be_android_configure_target)
# =============================================================================
# The game is the shared library lib<Name>.so: SDL's Java activity (external/SDL/android-project) loads libSDL3.so and then the game's
# library, and calls its SDL_main (src/main.cpp includes <SDL3/SDL_main.h> there). The APK is not built by CMake: tools/mobile/android_apk.py
# reads <binary dir>/android/<Name>.json, written here, and packs the libraries, the content and the notices with the build tools of the
# Android SDK (mobile/CLAUDE.md). No checkout path is compiled into the library: the content travels in the APK's assets. A phone has no
# shader tool, so the APK takes the .shaderbin files of a desktop cook: ENGINE_ANDROID_SHADER_DIR names its folder (tools/mobile does the cook).
include_guard(GLOBAL)

# be_android_configure_target(<target> GAME_ROOT <dir> [NOTICES_FILE <path or generator expression>])
function(be_android_configure_target TARGET_NAME)
    cmake_parse_arguments(ARG "" "GAME_ROOT;NOTICES_FILE" "" ${ARGN})
    if(NOT ARG_GAME_ROOT)
        message(FATAL_ERROR "be_android_configure_target(${TARGET_NAME}): GAME_ROOT is required")
    endif()

    set(ENGINE_ANDROID_SHADER_DIR "" CACHE PATH "A folder a desktop cook wrote (<desktop build>/cooked/<Game>): the APK takes the .shaderbin files of its layer<k>/config/shaders")

    # SDL's activity finds the library by the name the manifest of the APK gives it, so the name stays the target's
    set_target_properties(${TARGET_NAME} PROPERTIES OUTPUT_NAME ${TARGET_NAME})
    target_link_libraries(${TARGET_NAME} PRIVATE android log)

    set(_LIBRARIES "\"$<TARGET_FILE:${TARGET_NAME}>\"")
    foreach(_LIBRARY SDL3-shared SDL3_image-shared)
        if(TARGET ${_LIBRARY})
            string(APPEND _LIBRARIES ",\n    \"$<TARGET_FILE:${_LIBRARY}>\"")
        endif()
    endforeach()

    file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/android/${TARGET_NAME}.json" CONTENT
"{
  \"format\": 1,
  \"target\": \"${TARGET_NAME}\",
  \"abi\": \"${ANDROID_ABI}\",
  \"minSdk\": ${ANDROID_PLATFORM_LEVEL},
  \"buildType\": \"${CMAKE_BUILD_TYPE}\",
  \"engineRoot\": \"${BAGI_ENGINE_DIR}\",
  \"gameRoot\": \"${ARG_GAME_ROOT}\",
  \"notices\": \"${ARG_NOTICES_FILE}\",
  \"shaderDir\": \"${ENGINE_ANDROID_SHADER_DIR}\",
  \"libraries\": [
    ${_LIBRARIES}
  ]
}
")
endfunction()
