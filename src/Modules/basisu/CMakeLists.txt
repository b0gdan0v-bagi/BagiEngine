# Basis Universal - GPU texture supercompression by Binomial: the transcoder, the encoder and Zstandard (Vendored)
# transcoder/, encoder/ and zstd/ are the upstream tree and are never edited (README.md). This file stands in for upstream's
# CMakeLists.txt, which is not taken.

# Upstream requires no strict aliasing of both libraries (MSVC never assumes it)
if(MSVC)
    set(BASISU_OPTIONS /w /D_CRT_SECURE_NO_WARNINGS)
    set(BASISU_NO_EXCEPTIONS /EHs-c-)
else()
    set(BASISU_OPTIONS -w -fno-strict-aliasing)
    set(BASISU_NO_EXCEPTIONS -fno-exceptions)
endif()

function(basisu_add_library name)
    add_library(${name} STATIC ${ARGN})
    target_compile_options(${name} PRIVATE ${BASISU_OPTIONS})
    # The output directory is named because this folder is added before BagiEngine.cmake sets the engine's output directories;
    # built only for a target that links it
    set_target_properties(${name} PROPERTIES
        EXCLUDE_FROM_ALL ON
        FOLDER "External"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
endfunction()

# The encoder is a tool of the machine that makes the content: a page and a phone only read what it wrote
set(BASISU_WITH_ENCODER ON)
if(ENGINE_TARGET_WEB OR ENGINE_TARGET_MOBILE)
    set(BASISU_WITH_ENCODER OFF)
endif()

# A program that links both libraries must get one Zstandard object: the encoder needs the compressor, and zstd.c holds the
# decompressor too, so a build with the encoder gives the transcoder that file; elsewhere the decoder-only one
if(BASISU_WITH_ENCODER)
    basisu_add_library(basisu_zstd zstd/zstd.c)
else()
    basisu_add_library(basisu_zstd zstd/zstddeclib.c)
endif()

basisu_add_library(basisu_transcoder transcoder/basisu_transcoder.cpp)
target_compile_options(basisu_transcoder PRIVATE ${BASISU_NO_EXCEPTIONS})
# Includes are <basisu/transcoder/...> and <basisu/encoder/...>
target_include_directories(basisu_transcoder PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(basisu_transcoder PRIVATE basisu_zstd)

# PUBLIC: the headers change with these, so every includer has to agree. KTX2 with Zstandard, UASTC as the source and ASTC, BC7,
# ETC2 and RGBA8 as targets are what the engine reads; the tables of every other format stay out of the program
target_compile_definitions(basisu_transcoder PUBLIC
    BASISD_SUPPORT_KTX2=1
    BASISD_SUPPORT_KTX2_ZSTD=1
    BASISD_SUPPORT_UASTC=1
    BASISD_SUPPORT_ASTC=1
    BASISD_SUPPORT_BC7_MODE5=1
    BASISD_SUPPORT_ETC2_EAC_A8=1
    BASISD_SUPPORT_DXT1=0
    BASISD_SUPPORT_DXT5A=0
    BASISD_SUPPORT_PVRTC1=0
    BASISD_SUPPORT_PVRTC2=0
    BASISD_SUPPORT_ATC=0
    BASISD_SUPPORT_FXT1=0
    BASISD_SUPPORT_ETC2_EAC_RG11=0
    # Unused too, but the release does not compile with either off: the XBC7 decoder, always included, needs the types of XUASTC,
    # and XUASTC needs the helpers of UASTC HDR
    BASISD_SUPPORT_UASTC_HDR=1
    BASISD_SUPPORT_XUASTC=1)

if(BASISU_WITH_ENCODER)
    file(GLOB BASISU_ENCODER_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/encoder/*.cpp)
    # The C API of upstream's WebAssembly and Python modules, not a part of the library
    list(REMOVE_ITEM BASISU_ENCODER_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/encoder/basisu_wasm_api.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/encoder/basisu_wasm_transcoder_api.cpp)
    basisu_add_library(basisu_encoder ${BASISU_ENCODER_SOURCES} encoder/3rdparty/android_astc_decomp.cpp)
    target_compile_options(basisu_encoder PRIVATE ${BASISU_NO_EXCEPTIONS})
    # A static SDL_image defines QOI's functions too: the encoder's copy takes names of its own, so one program can link both
    target_compile_definitions(basisu_encoder PRIVATE
        qoi_encode=basisu_qoi_encode
        qoi_decode=basisu_qoi_decode
        qoi_read=basisu_qoi_read
        qoi_write=basisu_qoi_write)
    find_package(Threads REQUIRED)
    target_link_libraries(basisu_encoder
        PUBLIC basisu_transcoder
        PRIVATE basisu_zstd Threads::Threads)
endif()
