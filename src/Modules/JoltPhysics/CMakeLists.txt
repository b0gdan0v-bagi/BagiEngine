# Jolt Physics - 3D physics by Jorrit Rouwe (Vendored)
# Jolt/ is the upstream tree and is never edited (README.md). This file includes upstream's Jolt/Jolt.cmake, which builds the static
# library, and not Build/CMakeLists.txt: that one sets global flags, configurations and a static MSVC runtime for its whole directory.
# Jolt.cmake reads the variables below, each one an option of upstream's Build/CMakeLists.txt (README.md has the table).

set(PHYSICS_REPO_ROOT ${CMAKE_CURRENT_SOURCE_DIR})

# SDL_image leaves BUILD_SHARED_LIBS ON in the cache; the normal variable keeps this library static
set(BUILD_SHARED_LIBS OFF)
set(JPH_BUILD_SHARED_LIBS OFF)

# Pinned: the precision and the layer width change the ABI of the headers every includer sees
set(DOUBLE_PRECISION OFF)
set(OBJECT_LAYER_BITS 16)
# The engine's determinism contract (Physics/CLAUDE.md): no FMA, and the define reaches every includer through the target
set(CROSS_PLATFORM_DETERMINISTIC ON)
# The engine sets debug information for all its targets itself
set(GENERATE_DEBUG_SYMBOLS OFF)
set(FLOATING_POINT_EXCEPTIONS_ENABLED OFF)
set(JPH_USE_WASM64 OFF)

# The engine has its own serialization; the object stream is code size
set(ENABLE_OBJECT_STREAM OFF)
# GPU and CPU compute for soft bodies: nothing needs it, and JPH_USE_VK would look for the Vulkan SDK
set(JPH_USE_DX12 OFF)
set(JPH_USE_VK OFF)
set(JPH_USE_MTL OFF)
set(JPH_USE_CPU_COMPUTE OFF)
# The engine's profiler is its own
set(PROFILER_IN_DEBUG_AND_RELEASE OFF)
set(PROFILER_IN_DISTRIBUTION OFF)
# The debug draw of the engine needs JPH_DEBUG_RENDERER in every build type; upstream defines it only in Debug and Release otherwise
set(DEBUG_RENDERER_IN_DISTRIBUTION ON)
set(TRACK_BROADPHASE_STATS OFF)
set(TRACK_NARROWPHASE_STATS OFF)
set(JPH_TRACK_SIMULATION_STATS OFF)
# JoltRuntime puts the allocator on the engine's
set(DISABLE_CUSTOM_ALLOCATOR OFF)

# Assertions where the engine keeps its own (Box2D has them in the same builds); JPH_DEBUG comes with the Debug configuration
if(CMAKE_BUILD_TYPE STREQUAL "Debug" OR CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo")
    set(USE_ASSERTS ON)
else()
    set(USE_ASSERTS OFF)
endif()

# Every instruction-set option OFF. Jolt hands its -m flags to every target that links it, but the precompiled header of BECoreModule is
# reused by every module and Clang rejects a translation unit with other target features than the PCH. So x86 stays at the engine's
# SSE2 baseline and the web page runs scalar Jolt; arm64 has no flags. Raising it needs the same flags engine-wide.
set(USE_SSE4_1 OFF)
set(USE_SSE4_2 OFF)
set(USE_AVX OFF)
set(USE_AVX2 OFF)
set(USE_AVX512 OFF)
set(USE_LZCNT OFF)
set(USE_TZCNT OFF)
set(USE_F16C OFF)
set(USE_FMADD OFF)
set(USE_WASM_SIMD OFF)

include(${PHYSICS_REPO_ROOT}/Jolt/Jolt.cmake)

# No -fno-rtti: JoltJobSystem derives from a Jolt class and the engine compiles with RTTI, so the typeinfo has to be in the library.
# The vendored libraries are added before the engine's global flags (and its ENGINE_NO_EXCEPTIONS option), so the flag is named here
if(NOT MSVC)
    target_compile_options(Jolt PRIVATE -fno-exceptions)
else()
    target_compile_options(Jolt PRIVATE /EHs-c-)
endif()
target_compile_options(Jolt PRIVATE ${BE_DETERMINISTIC_FLOAT_OPTION})

# Jolt.cmake hands -pthread to every includer, and clang refuses a translation unit that has it when the precompiled header of BECoreModule
# does not ("POSIX thread support was disabled in PCH file"). Jolt itself keeps it; the link option stays for the includers.
# On x86 it also hands -msse2 (its fallback with every SIMD option OFF) and -mfpmath=sse, which the PCH rejects the same way ("compiled with
# the target feature '+sse2' but the AST file was not"). Both are the x86-64 baseline the PCH was built with, so the includers lose nothing;
# Jolt's own sources keep them (a PUBLIC option is in its COMPILE_OPTIONS too)
get_target_property(JOLT_INTERFACE_OPTIONS Jolt INTERFACE_COMPILE_OPTIONS)
if(JOLT_INTERFACE_OPTIONS)
    list(REMOVE_ITEM JOLT_INTERFACE_OPTIONS -pthread -msse2 -mfpmath=sse)
    set_target_properties(Jolt PROPERTIES INTERFACE_COMPILE_OPTIONS "${JOLT_INTERFACE_OPTIONS}")
    if(NOT WIN32 AND NOT EMSCRIPTEN)
        target_compile_options(Jolt PRIVATE -pthread)
    endif()
endif()

# The output directory is named because this folder is added before BagiEngine.cmake sets the engine's output directories; built only
# for a target that links it, as box2d
set_target_properties(Jolt PROPERTIES
    EXCLUDE_FROM_ALL ON
    FOLDER "External"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
