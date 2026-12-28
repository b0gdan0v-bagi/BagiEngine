#!/bin/sh
# The compiler launcher of a Clang build with ccache (cmake/BagiCompilerCache.cmake):
#
#   BagiCcacheLauncher.sh <ccache> <base_dir or "-"> <compiler> <arguments...>
#
# What it does with a PCH and why: cmake/BagiCompilerCache.cmake. The same rule is in cmake/BagiCcacheLauncher.py: keep the sloppiness, the
# variables, the way the -o of the PCH is found (the last "-o <file>" or "-o<file>"; emcc joins them) and the exit code in step.
ccache=$1
base_dir=$2
shift 2

for argument in "$@"; do
    if [ "$argument" = "-emit-pch" ]; then
        "$@" || exit $?
        output=
        previous=
        for argument in "$@"; do
            if [ "$previous" = "-o" ]; then
                output=$argument
            fi
            case $argument in
                -o?*) output=${argument#-o} ;;
            esac
            previous=$argument
        done
        if [ -n "$output" ]; then
            printf 'bagi-pch\n' >"$output.sum"
        fi
        exit 0
    fi
done

CCACHE_SLOPPINESS=pch_defines,time_macros,include_file_mtime,include_file_ctime
CCACHE_PCH_EXTSUM=1
export CCACHE_SLOPPINESS CCACHE_PCH_EXTSUM
if [ "$base_dir" != "-" ]; then
    CCACHE_BASEDIR=$base_dir
    CCACHE_NOHASHDIR=1
    export CCACHE_BASEDIR CCACHE_NOHASHDIR
fi
for argument in "$@"; do
    case $argument in
        -fsanitize-ignorelist=*)
            CCACHE_EXTRAFILES=${CCACHE_EXTRAFILES:+$CCACHE_EXTRAFILES:}${argument#-fsanitize-ignorelist=}
            export CCACHE_EXTRAFILES
            ;;
    esac
done
exec "$ccache" "$@"
