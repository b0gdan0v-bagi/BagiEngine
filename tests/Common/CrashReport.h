#pragma once

namespace BECore::Tests {

    /**
     * @brief Makes an unhandled exception of this process (an access violation, not an abort()) print its address, its module and the stack of the thread that crashed to stderr
     *
     * ctest says no more than "SegFault" of a crash. gtest answers for one in the body of a case by itself, without a stack
     * (`--gtest_catch_exceptions=0` leaves it to this report); one on another thread, of a driver or a layer for example, reaches only this.
     *
     * An abort() and an assertion of the debug CRT write their message to stderr too, instead of a window that holds the process.
     *
     * @note Windows only; elsewhere the call does nothing: the system writes a crash report
     */
    void InstallCrashReport();

}  // namespace BECore::Tests
