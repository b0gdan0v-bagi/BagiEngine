# Box2D - 2D physics by Erin Catto (Vendored)
# box2d/ is the upstream tree and is never edited (README.md). Its own CMakeLists.txt builds the static library, so that its
# determinism and SIMD flags stay upstream's.

# SDL_image leaves BUILD_SHARED_LIBS ON in the cache; the normal variable keeps this library static
set(BUILD_SHARED_LIBS OFF)
# Pinned: the precision changes the ABI of the headers, and without SIMD another solver path would run
set(BOX2D_DISABLE_SIMD OFF)
set(BOX2D_DOUBLE_PRECISION OFF)

add_subdirectory(box2d EXCLUDE_FROM_ALL)

# The output directory is named because this folder is added before BagiEngine.cmake sets the engine's output directories
set_target_properties(box2d PROPERTIES
    FOLDER "External"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
