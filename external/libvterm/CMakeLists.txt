# libvterm - terminal emulator library (Vendored, editor only)
# Version 0.3.3 of https://www.leonerd.org.uk/code/libvterm/libvterm-0.3.3.tar.gz
# SHA-256 09156f43dd2128bd347cbeebe50d9a571d32c64e0cf18d211197946aff7226e0
# include/ and LICENSE are the tarball's files, src/ is patched: what a program prints is untrusted. On an update compare with the
# next tarball and re-apply or drop each fix:
#   parser.c, vterm_internal.h: the parameters of a CSI stop at CSI_ARGS_MAX; a CSI number and an OSC command number are bounded
#   parser.c: the length of a string does not underflow when a write ends in ESC and then a control byte
#   state.c: REP with no character to repeat does nothing, and stops before the end of the row
#   screen.c: a wide character with no cell for its right half writes none
#   state.c: a restored cursor is clamped to the present size
#   state.c: a scroll region that no longer fits after a resize is dropped
#   vterm_internal.h: a double-width row of a 1-column screen is 1 wide
#   state.c: a C1 control written in UTF-8 takes no column
#   state.c: the selector of a status request (DECRQSS) is read unsigned
#   state.c: combining marks written after their glyph stop at VTERM_MAX_CHARS_PER_CELL
#   state.c: the status request of the cursor shape answers a block when no shape was ever set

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
