# =============================================================================
# Third-party notices of a release build
# =============================================================================
# Included by cmake/BagiEngine.cmake. Depends on nothing else of the engine setup (CI/scripts/tests/test_notices_cmake.py
# includes this file alone into a throwaway project), only on the Python3 package a caller has found.
#
#   be_add_third_party_notices(<target> [GAME_NOTICES <file>] [PER_TARGET])
#       After <target> is linked, CI/scripts/third_party_notices_bundle.py writes the notices of the engine's THIRD_PARTY_NOTICES.md
#       (and of <file>, a game's own table of the same format, its paths relative to the folder of <file>) next to the product:
#         desktop           <the folder of the executable>/THIRD_PARTY_NOTICES.txt
#         macOS app bundle  <X.app>/Contents/Resources/THIRD_PARTY_NOTICES.txt (a target with MACOSX_BUNDLE)
#         web               <the folder of the page>/<target>.notices.txt (tools/web/package.py publishes it)
#         PER_TARGET        <the folder of the executable>/<target>.notices.txt: for a program that shares its folder with other
#                           products, whose THIRD_PARTY_NOTICES.txt it must not write
#       A web build (ENGINE_TARGET_WEB) passes `--platform web`: the rows only a page carries are in its file and in no other.
#       The tables and the script are link dependencies of <target>, so an edit of a table writes the file again; the script writes
#       only when the text changed. Without Python the build gets one warning and no file.
#       Android (ENGINE_TARGET_ANDROID, not PER_TARGET): a second step then appends the NDK's licence texts, which lie outside any
#       checkout (tools/mobile/android_notices.py); a missing text fails the build.
#
#   be_third_party_notices_file(<var> <target> [PER_TARGET])
#       Sets <var> to the generator expression of the file be_add_third_party_notices writes for <target> (the ctest entry reads it).
#
#   be_game_notices_table(<var> <default folder> <file>)
#       Sets <var> to the absolute path of the game's own table for a product: <file> (a relative one is taken from the calling
#       folder), or, when <file> is empty, <default folder>/THIRD_PARTY_NOTICES.md if it exists. Empty without such a table and for the
#       engine's own, which is never taken as a game's.
#
#   BE_NOTICES_PLATFORM_ARGS
#       The platform arguments of the script for this build: whoever verifies a file passes the ones it was built with.

get_filename_component(BE_NOTICES_ENGINE_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(BE_NOTICES_SCRIPT "${BE_NOTICES_ENGINE_DIR}/CI/scripts/third_party_notices_bundle.py")
set(BE_NOTICES_ANDROID_SCRIPT "${BE_NOTICES_ENGINE_DIR}/tools/mobile/android_notices.py")
set(BE_NOTICES_FILE_NAME "THIRD_PARTY_NOTICES.txt")
set(BE_NOTICES_PLATFORM_ARGS "")
if(ENGINE_TARGET_WEB)
    set(BE_NOTICES_PLATFORM_ARGS --platform web)
endif()

function(be_game_notices_table OUT_VAR DEFAULT_DIR TABLE)
    if(NOT TABLE AND EXISTS "${DEFAULT_DIR}/THIRD_PARTY_NOTICES.md")
        set(TABLE "${DEFAULT_DIR}/THIRD_PARTY_NOTICES.md")
    endif()
    if(TABLE)
        # The ctest verify runs in the binary dir, so a relative path must not reach it raw
        get_filename_component(TABLE "${TABLE}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        get_filename_component(_TABLE_REAL "${TABLE}" REALPATH)
        get_filename_component(_ENGINE_REAL "${BE_NOTICES_ENGINE_DIR}/THIRD_PARTY_NOTICES.md" REALPATH)
        if(_TABLE_REAL STREQUAL _ENGINE_REAL)
            set(TABLE "")
        endif()
    endif()
    set(${OUT_VAR} "${TABLE}" PARENT_SCOPE)
endfunction()

function(be_third_party_notices_file OUT_VAR TARGET_NAME)
    cmake_parse_arguments(ARG "PER_TARGET" "" "" ${ARGN})
    if(ENGINE_TARGET_WEB OR ARG_PER_TARGET)
        set(_OUT "$<TARGET_FILE_DIR:${TARGET_NAME}>/${TARGET_NAME}.notices.txt")
    else()
        # TARGET_BUNDLE_CONTENT_DIR is the Contents folder of an .app, and the folder of the file of any other target
        set(_OUT "$<IF:$<BOOL:$<TARGET_PROPERTY:${TARGET_NAME},MACOSX_BUNDLE>>,$<TARGET_BUNDLE_CONTENT_DIR:${TARGET_NAME}>/Resources,$<TARGET_FILE_DIR:${TARGET_NAME}>>/${BE_NOTICES_FILE_NAME}")
    endif()
    set(${OUT_VAR} "${_OUT}" PARENT_SCOPE)
endfunction()

function(be_add_third_party_notices TARGET_NAME)
    cmake_parse_arguments(ARG "PER_TARGET" "GAME_NOTICES" "" ${ARGN})

    if(NOT Python3_FOUND)
        message(WARNING "be_add_third_party_notices(${TARGET_NAME}): Python3 not found, the third-party notices file is not written")
        return()
    endif()
    set(_PER_TARGET "")
    if(ARG_PER_TARGET)
        set(_PER_TARGET PER_TARGET)
    endif()
    be_third_party_notices_file(_OUT ${TARGET_NAME} ${_PER_TARGET})

    set(_DEPENDS "${BE_NOTICES_ENGINE_DIR}/THIRD_PARTY_NOTICES.md" "${BE_NOTICES_SCRIPT}")
    set(_GAME_ARGS "")
    if(ARG_GAME_NOTICES)
        get_filename_component(_GAME_NOTICES "${ARG_GAME_NOTICES}" ABSOLUTE)
        get_filename_component(_GAME_ROOT "${_GAME_NOTICES}" DIRECTORY)
        list(APPEND _GAME_ARGS --game-notices "${_GAME_NOTICES}" --game-root "${_GAME_ROOT}")
        list(APPEND _DEPENDS "${_GAME_NOTICES}")
    endif()

    add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
        COMMAND ${Python3_EXECUTABLE} "${BE_NOTICES_SCRIPT}" build --root "${BE_NOTICES_ENGINE_DIR}" --out "${_OUT}" ${BE_NOTICES_PLATFORM_ARGS} ${_GAME_ARGS}
        COMMENT "Writing the third-party notices of ${TARGET_NAME}"
        VERBATIM)
    set_property(TARGET ${TARGET_NAME} APPEND PROPERTY LINK_DEPENDS ${_DEPENDS})

    if(ENGINE_TARGET_ANDROID AND NOT ARG_PER_TARGET)
        if(NOT ANDROID_NDK_ROOT)
            message(FATAL_ERROR "be_add_third_party_notices(${TARGET_NAME}): ANDROID_NDK_ROOT is empty, the NDK's licence texts cannot be "
                                "found (cmake/android/BagiAndroidToolchain.cmake sets it)")
        endif()
        # POST_BUILD steps run in the order they were added: the bundler's step above writes the file this one appends to
        add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
            COMMAND ${Python3_EXECUTABLE} "${BE_NOTICES_ANDROID_SCRIPT}" append --notices "${_OUT}" --ndk "${ANDROID_NDK_ROOT}" --build-type "${CMAKE_BUILD_TYPE}"
            COMMENT "Adding the NDK's licence texts to the third-party notices of ${TARGET_NAME}"
            VERBATIM)
        set_property(TARGET ${TARGET_NAME} APPEND PROPERTY LINK_DEPENDS "${BE_NOTICES_ANDROID_SCRIPT}")
    endif()
endfunction()
