#!/bin/sh
# EM_COMPILER_WRAPPER of the web build (cmake/BagiCompilerCache.cmake): emcc puts one executable path, with no arguments, in front of
# the real clang++ call, so the ccache program and the base_dir reach this script through the environment of the compile
# (BE_CCACHE_PROGRAM, BE_CCACHE_BASE_DIR, empty for none). It is not a second rule: the launcher of the desktop Clang builds does the work.
exec sh "$(dirname "$0")/BagiCcacheLauncher.sh" "$BE_CCACHE_PROGRAM" "${BE_CCACHE_BASE_DIR:--}" "$@"
