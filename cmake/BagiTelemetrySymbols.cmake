# The POST_BUILD step of be_link_telemetry_receiver (cmake/BagiEngine.cmake): keeps what the crash stacks of a build are read by
# (tools/telemetry/CLAUDE.md, "Symbols"). A script of its own, so that no failure fails the build, a Python too old to run the
# tool included.
execute_process(COMMAND "${PYTHON}" "${TOOL}" keep-symbols "${BINARY}" --target "${TARGET_NAME}" RESULT_VARIABLE RESULT)
if(NOT RESULT STREQUAL "0")
    message(WARNING "The symbols of ${TARGET_NAME} were not kept, so its crash reports will not be readable (${RESULT})")
endif()
