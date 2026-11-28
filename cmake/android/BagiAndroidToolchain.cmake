# The toolchain file of the android-* presets: finds the Android NDK and hands over to its own android.toolchain.cmake.
# The presets cannot name the NDK (its folder carries a version and differs per machine), so the search is here, in this order:
# the cache variable or environment variable ANDROID_NDK_ROOT, ANDROID_NDK_HOME, then the newest ndk/<version> of the SDK
# (ANDROID_HOME, ANDROID_SDK_ROOT, else ~/Library/Android/sdk on macOS and ~/Android/Sdk elsewhere).
# Install one with: sdkmanager "ndk;<version>" (mobile/CLAUDE.md). The ABI and the API level are the presets' (ANDROID_ABI, ANDROID_PLATFORM).
include_guard(GLOBAL)

function(_be_find_android_ndk RESULT)
    foreach(_NAME ANDROID_NDK_ROOT ANDROID_NDK_HOME)
        if(DEFINED ${_NAME} AND EXISTS "${${_NAME}}/build/cmake/android.toolchain.cmake")
            set(${RESULT} "${${_NAME}}" PARENT_SCOPE)
            return()
        endif()
        if(DEFINED ENV{${_NAME}} AND EXISTS "$ENV{${_NAME}}/build/cmake/android.toolchain.cmake")
            set(${RESULT} "$ENV{${_NAME}}" PARENT_SCOPE)
            return()
        endif()
    endforeach()

    set(_SDKS "")
    foreach(_NAME ANDROID_HOME ANDROID_SDK_ROOT)
        if(DEFINED ENV{${_NAME}})
            list(APPEND _SDKS "$ENV{${_NAME}}")
        endif()
    endforeach()
    if(CMAKE_HOST_APPLE)
        list(APPEND _SDKS "$ENV{HOME}/Library/Android/sdk")
    elseif(CMAKE_HOST_WIN32)
        list(APPEND _SDKS "$ENV{LOCALAPPDATA}/Android/Sdk")
    else()
        list(APPEND _SDKS "$ENV{HOME}/Android/Sdk")
    endif()
    foreach(_SDK ${_SDKS})
        file(GLOB _NDKS LIST_DIRECTORIES true "${_SDK}/ndk/*")
        list(FILTER _NDKS INCLUDE REGEX "/[0-9]+\\.[0-9]+\\.[0-9]+$")
        if(_NDKS)
            # The highest version first: a natural sort compares 29.0.x below 30.0.x
            list(SORT _NDKS COMPARE NATURAL ORDER DESCENDING)
            list(GET _NDKS 0 _NEWEST)
            if(EXISTS "${_NEWEST}/build/cmake/android.toolchain.cmake")
                set(${RESULT} "${_NEWEST}" PARENT_SCOPE)
                return()
            endif()
        endif()
    endforeach()
    set(${RESULT} "" PARENT_SCOPE)
endfunction()

_be_find_android_ndk(BE_ANDROID_NDK)
if(NOT BE_ANDROID_NDK)
    message(FATAL_ERROR "No Android NDK found: set ANDROID_NDK_ROOT, or install one into the SDK with: sdkmanager \"ndk;<version>\" "
                        "(searched ANDROID_NDK_ROOT, ANDROID_NDK_HOME, <ANDROID_HOME>/ndk/*, <ANDROID_SDK_ROOT>/ndk/* and the default SDK folder)")
endif()
# The NDK's toolchain file is read again for every try_compile, which does not see this file's variables: the cache keeps the path
set(ANDROID_NDK_ROOT "${BE_ANDROID_NDK}" CACHE PATH "The Android NDK of this build (cmake/android/BagiAndroidToolchain.cmake)")
set(ANDROID_NDK "${BE_ANDROID_NDK}")
include("${BE_ANDROID_NDK}/build/cmake/android.toolchain.cmake")
