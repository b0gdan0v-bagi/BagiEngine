# Luau - the script language by Roblox, the VM and the compiler only (Vendored)
# VM/, Compiler/, Ast/, Bytecode/ and Common/ are the upstream tree and are never edited (README.md). This file stands in for
# upstream's CMakeLists.txt and Sources.cmake, which are not taken: the targets, include roots and link order are theirs.

# Lua errors are longjmp and not C++ exceptions, so the VM builds without them and runs under the engine's code, which has none.
# The parser and the compiler throw and catch their own inside luau_compile, so they need exceptions whatever the engine's setting is.
if(MSVC)
    set(LUAU_NO_EXCEPTIONS /EHs-c-)
    set(LUAU_EXCEPTIONS /EHsc)
    set(LUAU_WARNINGS_OFF /w /D_CRT_SECURE_NO_WARNINGS)
else()
    set(LUAU_NO_EXCEPTIONS -fno-exceptions)
    set(LUAU_EXCEPTIONS -fexceptions)
    set(LUAU_WARNINGS_OFF -w)
endif()

function(luau_add_library name folder)
    file(GLOB sources ${CMAKE_CURRENT_SOURCE_DIR}/${folder}/src/*.cpp)
    add_library(${name} STATIC ${sources})
    target_include_directories(${name} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/${folder}/include)
    target_compile_features(${name} PUBLIC cxx_std_17)
    target_compile_options(${name} PRIVATE ${LUAU_WARNINGS_OFF})
    # Optimised on the web in Debug too: the unoptimised frames of the interpreter and the parser are so big that the browser's call
    # stack ends before Luau's limit of nested C calls does, and a runaway recursion of a script kills the page instead of being its error
    if(EMSCRIPTEN)
        target_compile_options(${name} PRIVATE -O2)
    endif()
    # The output directory is named because this folder is added before BagiEngine.cmake sets the engine's output directories;
    # built only for a target that links it
    set_target_properties(${name} PROPERTIES
        EXCLUDE_FROM_ALL ON
        FOLDER "External"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
endfunction()

luau_add_library(Luau.Common Common)
luau_add_library(Luau.Ast Ast)
luau_add_library(Luau.Bytecode Bytecode)
luau_add_library(Luau.Compiler Compiler)
luau_add_library(Luau.VM VM)

target_link_libraries(Luau.Ast PUBLIC Luau.Common)
target_link_libraries(Luau.Bytecode PUBLIC Luau.Common)
target_link_libraries(Luau.Compiler PUBLIC Luau.Ast Luau.Bytecode)
target_link_libraries(Luau.VM PUBLIC Luau.Common)

foreach(library Luau.Common Luau.Ast Luau.Bytecode Luau.Compiler)
    target_compile_options(${library} PRIVATE ${LUAU_EXCEPTIONS})
endforeach()
# Emscripten catches nothing unless the link says so too
if(EMSCRIPTEN)
    target_link_options(Luau.Ast INTERFACE -fexceptions)
    target_link_options(Luau.Compiler INTERFACE -fexceptions)
endif()

# PUBLIC: luaconf.h reads it, so every includer has to see the VM's error mechanism
target_compile_definitions(Luau.VM PUBLIC LUA_USE_LONGJMP=1)
target_compile_options(Luau.VM PRIVATE ${LUAU_NO_EXCEPTIONS})

# The compiler folds constants with its own arithmetic, so it takes the VM's float rule
target_compile_options(Luau.VM PRIVATE ${BE_DETERMINISTIC_FLOAT_OPTION})
target_compile_options(Luau.Compiler PRIVATE ${BE_DETERMINISTIC_FLOAT_OPTION})

# Upstream's own flags for the interpreter: sqrt as one instruction, and no SSA redundancy elimination in VS2022's cl
if(NOT MSVC)
    target_compile_options(Luau.VM PRIVATE -fno-math-errno)
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/VM/src/lvmexecute.cpp PROPERTIES COMPILE_OPTIONS /d2ssa-pre-)
endif()
