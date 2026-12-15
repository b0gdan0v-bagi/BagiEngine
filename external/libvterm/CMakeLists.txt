# libvterm - terminal emulator library (Vendored, editor only)
# Version 0.3.3 of https://www.leonerd.org.uk/code/libvterm/libvterm-0.3.3.tar.gz
# SHA-256 09156f43dd2128bd347cbeebe50d9a571d32c64e0cf18d211197946aff7226e0
# include/, src/ and LICENSE are the tarball's files unmodified; compare them with the next tarball to update.

add_library(libvterm STATIC
    src/encoding.c
    src/keyboard.c
    src/mouse.c
    src/parser.c
    src/pen.c
    src/screen.c
    src/state.c
    src/unicode.c
    src/vterm.c
)

target_include_directories(libvterm
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)

set_target_properties(libvterm PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)

# Disable warnings for external library
if(MSVC)
    target_compile_options(libvterm PRIVATE /W0)
elseif(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(libvterm PRIVATE -w)
endif()

# Group in IDE
set_target_properties(libvterm PROPERTIES FOLDER "External")
