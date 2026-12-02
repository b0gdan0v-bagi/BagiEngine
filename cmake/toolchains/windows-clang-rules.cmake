# Read by CMake after its own rules of a language (CMAKE_USER_MAKE_RULES_OVERRIDE of windows.cmake): what those rules take from the PATH of a
# Visual Studio environment comes from the folders windows.cmake found.
get_filename_component(_be_sdk_bin "${CMAKE_MT}" DIRECTORY)
foreach(_lang C CXX)
    # CMake archives with `ar` syntax for clang++, and not every LLVM for Windows ships llvm-ar; the lib.exe of the MSVC libraries is always there
    set(CMAKE_${_lang}_CREATE_STATIC_LIBRARY "<CMAKE_AR> /nologo /out:<TARGET> <LINK_FLAGS> <OBJECTS>")
    # lld-link merges a manifest (cmake/windows/LongPaths.manifest) with an mt.exe that it looks for in PATH only
    if(CMAKE_${_lang}_LINK_EXECUTABLE AND NOT CMAKE_${_lang}_LINK_EXECUTABLE MATCHES "path_list_append")
        string(PREPEND CMAKE_${_lang}_LINK_EXECUTABLE "<CMAKE_COMMAND> -E env --modify \"PATH=path_list_append:${_be_sdk_bin}\" -- ")
    endif()
endforeach()
