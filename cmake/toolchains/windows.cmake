# The toolchain file of the Windows Ninja presets (windows-clang-*, windows-msvc-*): it finds the MSVC libraries and the Windows SDK and names
# them to the compiler, the linker and the resource compiler. So a configure, a build and a ctest run from any shell, with no Visual Studio
# environment and no Visual Studio IDE: the Build Tools ("Desktop development with C++") are enough.
#
# What is used, the first that exists:
#   MSVC libraries: ENGINE_VC_TOOLS_DIR (-D or environment), VCToolsInstallDir (a developer prompt), what vswhere lists, the newest toolset under
#                   the usual install folders (vswhere can list nothing although the toolset is there);
#   Windows SDK:    ENGINE_WINDOWS_SDK_DIR and ENGINE_WINDOWS_SDK_VERSION (-D or environment), the newest version of the installed Windows 10/11 kits.
# The compiler itself comes from the preset: clang++ from PATH, or ENGINE_WINDOWS_CL=ON for the `cl` of the toolset found here. The preset must not
# name `cl` too: the second configure would find another compiler than the full path of the first one and drop the cache.

# Every check of a compiler feature reads this file again, in a project of its own: the answers go along instead of being searched again
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES ENGINE_VC_TOOLS_DIR ENGINE_WINDOWS_SDK_DIR ENGINE_WINDOWS_SDK_VERSION ENGINE_WINDOWS_CL)

foreach(_name ENGINE_VC_TOOLS_DIR ENGINE_WINDOWS_SDK_DIR ENGINE_WINDOWS_SDK_VERSION)
    if(NOT ${_name} AND NOT "$ENV{${_name}}" STREQUAL "")
        set(${_name} "$ENV{${_name}}")
    endif()
endforeach()

set(_program_files_x86 "$ENV{ProgramFiles\(x86\)}")
if(NOT _program_files_x86)
    set(_program_files_x86 "C:/Program Files (x86)")
endif()
file(TO_CMAKE_PATH "${_program_files_x86}" _program_files_x86)
file(TO_CMAKE_PATH "$ENV{ProgramW6432}" _program_files)
if(NOT _program_files)
    set(_program_files "C:/Program Files")
endif()

# The newest toolset below the installations <roots>...; empty when none has the x64 libraries
function(_be_newest_vc_tools OUT_VAR)
    set(_found "")
    set(_found_version "0")
    foreach(_root ${ARGN})
        file(GLOB _candidates "${_root}/VC/Tools/MSVC/*")
        foreach(_candidate ${_candidates})
            get_filename_component(_version "${_candidate}" NAME)
            if(EXISTS "${_candidate}/lib/x64/libcmt.lib" AND _version VERSION_GREATER _found_version)
                set(_found "${_candidate}")
                set(_found_version "${_version}")
            endif()
        endforeach()
    endforeach()
    set(${OUT_VAR} "${_found}" PARENT_SCOPE)
endfunction()

if(NOT ENGINE_VC_TOOLS_DIR AND NOT "$ENV{VCToolsInstallDir}" STREQUAL "")
    set(ENGINE_VC_TOOLS_DIR "$ENV{VCToolsInstallDir}")
endif()
if(NOT ENGINE_VC_TOOLS_DIR)
    set(_vswhere "${_program_files_x86}/Microsoft Visual Studio/Installer/vswhere.exe")
    if(EXISTS "${_vswhere}")
        execute_process(
            COMMAND "${_vswhere}" -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath -utf8
            OUTPUT_VARIABLE _installations OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET
        )
        string(REPLACE "\\" "/" _installations "${_installations}")
        string(REGEX REPLACE "[\r\n]+" ";" _installations "${_installations}")
        _be_newest_vc_tools(ENGINE_VC_TOOLS_DIR ${_installations})
    endif()
endif()
if(NOT ENGINE_VC_TOOLS_DIR)
    file(GLOB _installations "${_program_files}/Microsoft Visual Studio/*/*" "${_program_files_x86}/Microsoft Visual Studio/*/*")
    _be_newest_vc_tools(ENGINE_VC_TOOLS_DIR ${_installations})
endif()
if(NOT ENGINE_VC_TOOLS_DIR)
    message(FATAL_ERROR
        "No MSVC libraries found. Install the Visual Studio Build Tools with the C++ workload (no IDE is needed):\n"
        "  winget install Microsoft.VisualStudio.2022.BuildTools --override \"--passive --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended\"\n"
        "or name the toolset: -DENGINE_VC_TOOLS_DIR=<...>/VC/Tools/MSVC/<version>")
endif()
file(TO_CMAKE_PATH "${ENGINE_VC_TOOLS_DIR}" ENGINE_VC_TOOLS_DIR)
string(REGEX REPLACE "/+$" "" ENGINE_VC_TOOLS_DIR "${ENGINE_VC_TOOLS_DIR}")
if(NOT EXISTS "${ENGINE_VC_TOOLS_DIR}/lib/x64/libcmt.lib")
    message(FATAL_ERROR "No MSVC libraries for x64 in '${ENGINE_VC_TOOLS_DIR}' (ENGINE_VC_TOOLS_DIR, or VCToolsInstallDir of a developer prompt)")
endif()

if(NOT ENGINE_WINDOWS_SDK_DIR)
    cmake_host_system_information(RESULT ENGINE_WINDOWS_SDK_DIR QUERY WINDOWS_REGISTRY
        "HKLM/SOFTWARE/Microsoft/Windows Kits/Installed Roots" VALUE "KitsRoot10" VIEW 32_64)
    if(NOT ENGINE_WINDOWS_SDK_DIR)
        set(ENGINE_WINDOWS_SDK_DIR "${_program_files_x86}/Windows Kits/10")
    endif()
endif()
file(TO_CMAKE_PATH "${ENGINE_WINDOWS_SDK_DIR}" ENGINE_WINDOWS_SDK_DIR)
string(REGEX REPLACE "/+$" "" ENGINE_WINDOWS_SDK_DIR "${ENGINE_WINDOWS_SDK_DIR}")
if(NOT ENGINE_WINDOWS_SDK_VERSION)
    set(ENGINE_WINDOWS_SDK_VERSION "0")
    file(GLOB _candidates "${ENGINE_WINDOWS_SDK_DIR}/Lib/10.*")
    foreach(_candidate ${_candidates})
        get_filename_component(_version "${_candidate}" NAME)
        # A version whose headers or tools were not installed with it is no use
        if(EXISTS "${_candidate}/um/x64/kernel32.lib" AND EXISTS "${ENGINE_WINDOWS_SDK_DIR}/Include/${_version}/um/windows.h"
            AND EXISTS "${ENGINE_WINDOWS_SDK_DIR}/bin/${_version}/x64/rc.exe" AND _version VERSION_GREATER ENGINE_WINDOWS_SDK_VERSION)
            set(ENGINE_WINDOWS_SDK_VERSION "${_version}")
        endif()
    endforeach()
    if(ENGINE_WINDOWS_SDK_VERSION STREQUAL "0")
        message(FATAL_ERROR
            "No Windows 10/11 SDK found under '${ENGINE_WINDOWS_SDK_DIR}'. Install one (it is a component of the Build Tools, or "
            "winget install Microsoft.WindowsSDK.10.0.26100), or name it: -DENGINE_WINDOWS_SDK_DIR=<...>/Windows Kits/10 -DENGINE_WINDOWS_SDK_VERSION=<version>")
    endif()
endif()

if(NOT EXISTS "${ENGINE_WINDOWS_SDK_DIR}/Lib/${ENGINE_WINDOWS_SDK_VERSION}/um/x64/kernel32.lib")
    message(FATAL_ERROR "No Windows SDK ${ENGINE_WINDOWS_SDK_VERSION} in '${ENGINE_WINDOWS_SDK_DIR}' (ENGINE_WINDOWS_SDK_VERSION, ENGINE_WINDOWS_SDK_DIR)")
endif()

# The flags below are `_INIT` ones: CMake takes them at the first configure of a build folder and keeps them. After an update of the Build
# Tools the compiler would be sent to a folder that is gone, and say only that a standard header is missing
function(_be_check_kept_flags VARIABLE MARK)
    string(FIND "${${VARIABLE}}" "${MARK}" _mark)
    if(_mark EQUAL -1)
        return()
    endif()
    foreach(_folder "${ENGINE_VC_TOOLS_DIR}" "${ENGINE_WINDOWS_SDK_DIR}" "${ENGINE_WINDOWS_SDK_VERSION}")
        string(FIND "${${VARIABLE}}" "${_folder}" _at)
        if(_at EQUAL -1)
            message(FATAL_ERROR
                "This build folder was configured with another MSVC toolset or Windows SDK; '${_folder}' is not the one it has. "
                "Configure it anew: cmake --preset <preset> --fresh")
        endif()
    endforeach()
endfunction()

set(_sdk_bin "${ENGINE_WINDOWS_SDK_DIR}/bin/${ENGINE_WINDOWS_SDK_VERSION}/x64")
set(_sdk_include "${ENGINE_WINDOWS_SDK_DIR}/Include/${ENGINE_WINDOWS_SDK_VERSION}")
set(_sdk_lib "${ENGINE_WINDOWS_SDK_DIR}/Lib/${ENGINE_WINDOWS_SDK_VERSION}")

set(CMAKE_RC_COMPILER "${_sdk_bin}/rc.exe")
set(CMAKE_MT "${_sdk_bin}/mt.exe")
set(CMAKE_AR "${ENGINE_VC_TOOLS_DIR}/bin/Hostx64/x64/lib.exe")
set(CMAKE_RC_STANDARD_INCLUDE_DIRECTORIES "${_sdk_include}/um" "${_sdk_include}/shared" "${_sdk_include}/ucrt" "${ENGINE_VC_TOOLS_DIR}/include")

if(ENGINE_WINDOWS_CL)
    set(_vc_bin "${ENGINE_VC_TOOLS_DIR}/bin/Hostx64/x64")
    set(CMAKE_C_COMPILER "${_vc_bin}/cl.exe")
    set(CMAKE_CXX_COMPILER "${_vc_bin}/cl.exe")
    set(_includes "${ENGINE_VC_TOOLS_DIR}/include" "${_sdk_include}/ucrt" "${_sdk_include}/shared" "${_sdk_include}/um" "${_sdk_include}/winrt")
    set(CMAKE_C_STANDARD_INCLUDE_DIRECTORIES ${_includes})
    set(CMAKE_CXX_STANDARD_INCLUDE_DIRECTORIES ${_includes})
    _be_check_kept_flags(CMAKE_EXE_LINKER_FLAGS "/LIBPATH:")
    foreach(_kind EXE SHARED MODULE)
        set(CMAKE_${_kind}_LINKER_FLAGS_INIT
            "/LIBPATH:\"${ENGINE_VC_TOOLS_DIR}/lib/x64\" /LIBPATH:\"${_sdk_lib}/ucrt/x64\" /LIBPATH:\"${_sdk_lib}/um/x64\"")
    endforeach()
else()
    # clang finds an installation by itself when it can; named here, it is the same one in every shell and the one rc and mt come from
    set(_roots "-Xmicrosoft-visualc-tools-root \"${ENGINE_VC_TOOLS_DIR}\" -Xmicrosoft-windows-sdk-root \"${ENGINE_WINDOWS_SDK_DIR}\" -Xmicrosoft-windows-sdk-version ${ENGINE_WINDOWS_SDK_VERSION}")
    _be_check_kept_flags(CMAKE_CXX_FLAGS "-Xmicrosoft-visualc-tools-root")
    set(CMAKE_C_FLAGS_INIT "${_roots}")
    set(CMAKE_CXX_FLAGS_INIT "${_roots}")
    set(CMAKE_USER_MAKE_RULES_OVERRIDE "${CMAKE_CURRENT_LIST_DIR}/windows-clang-rules.cmake")
endif()
