# Uses no project command, so a `cmake -P` script can include this file.
include_guard(GLOBAL)

# be_app_changelog_version(<app root> <out var>)
# The version in <app root>/changelog/version.txt, the file that turns an app's changelog on (tools/changelog/CLAUDE.md); empty without it.
function(be_app_changelog_version APP_ROOT OUT_VAR)
    set(_FILE "${APP_ROOT}/changelog/version.txt")
    if(NOT EXISTS "${_FILE}")
        set(${OUT_VAR} "" PARENT_SCOPE)
        return()
    endif()
    file(READ "${_FILE}" _VERSION)
    string(STRIP "${_VERSION}" _VERSION)
    if(NOT _VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
        message(FATAL_ERROR "${_FILE}: '${_VERSION}' is not a version x.y.z")
    endif()
    set(${OUT_VAR} "${_VERSION}" PARENT_SCOPE)
endfunction()
