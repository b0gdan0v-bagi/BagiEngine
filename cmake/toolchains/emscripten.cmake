# The toolchain file of the web-* presets. The Emscripten SDK is installed once per machine, outside every checkout, by
# CI/scripts/setup_emsdk.py into a folder named after its version; this file finds that folder by the same rule as the script's
# sdk_root() and includes the SDK's own toolchain file. The version is read from the script, so EMSDK_VERSION stays the only pin.
# CMake reads a toolchain file again for every try_compile project: nothing here may depend on a cache variable of the main project.

cmake_path(SET _beSetupScript NORMALIZE "${CMAKE_CURRENT_LIST_DIR}/../../CI/scripts/setup_emsdk.py")
file(STRINGS "${_beSetupScript}" _beVersionLine REGEX "^EMSDK_VERSION = \"[^\"]+\"$")
if(NOT _beVersionLine MATCHES "^EMSDK_VERSION = \"([^\"]+)\"$")
    message(FATAL_ERROR "No line `EMSDK_VERSION = \"<version>\"` in ${_beSetupScript}")
endif()
set(_beVersion "${CMAKE_MATCH_1}")

if(CMAKE_HOST_WIN32)
    # The same fallback as sdk_root() of the script when LOCALAPPDATA is not set.
    if(DEFINED ENV{LOCALAPPDATA} AND NOT "$ENV{LOCALAPPDATA}" STREQUAL "")
        file(TO_CMAKE_PATH "$ENV{LOCALAPPDATA}" _beBase)
    else()
        file(TO_CMAKE_PATH "$ENV{USERPROFILE}/AppData/Local" _beBase)
    endif()
    set(_beRoot "${_beBase}/bagi-emsdk")
else()
    set(_beRoot "$ENV{HOME}/.cache/bagi-emsdk")
endif()

set(_beSdkToolchain "${_beRoot}/${_beVersion}/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake")
if(NOT EXISTS "${_beSdkToolchain}")
    message(FATAL_ERROR "The Emscripten SDK ${_beVersion} is not installed in ${_beRoot}/${_beVersion}: run "
                        "`python CI/scripts/setup_emsdk.py` in the engine root (in a game: `python engine/CI/scripts/setup_emsdk.py`); "
                        "it downloads about 2 GB once per machine")
endif()

# A build folder keeps the compiler of its first configure, so after a change of EMSDK_VERSION it would go on with the old SDK's
# (half of its settings from one SDK, half from the other). It is stopped with the command that starts it over. A folder configured
# before this file existed never reads it: CMakeFiles/<cmake version>/CMakeSystem.cmake names the toolchain file of the first configure.
if(NOT CMAKE_IN_TRY_COMPILE)
    if(DEFINED BE_EMSDK_TOOLCHAIN AND NOT BE_EMSDK_TOOLCHAIN STREQUAL _beSdkToolchain)
        message(FATAL_ERROR "${CMAKE_BINARY_DIR} was configured with ${BE_EMSDK_TOOLCHAIN}, not with ${_beSdkToolchain}: "
                            "configure it again from scratch (`cmake --preset <preset> --fresh`)")
    endif()
    set(BE_EMSDK_TOOLCHAIN "${_beSdkToolchain}" CACHE INTERNAL "The SDK toolchain file this build folder was configured with")
    # A change of EMSDK_VERSION has to configure again (and then stop above), not build on with the old SDK unnoticed.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_beSetupScript}")
endif()
include("${_beSdkToolchain}")
