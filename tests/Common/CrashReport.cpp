#include "CrashReport.h"

#include <BECore/Assert/StackTrace.h>
#include <cstdio>

#if defined(PLATFORM_WINDOWS)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <crtdbg.h>
#include <windows.h>
#endif

namespace BECore::Tests {

#if defined(PLATFORM_WINDOWS)

    namespace {

        LONG WINAPI ReportCrash(EXCEPTION_POINTERS* info) {
            const EXCEPTION_RECORD& record = *info->ExceptionRecord;
            HMODULE module = nullptr;
            char path[MAX_PATH] = "no module";
            if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCSTR>(record.ExceptionAddress), &module)) {
                GetModuleFileNameA(module, path, MAX_PATH);
            }
            fprintf(stderr, "\n=== Crash: exception 0x%08lX at %p (%s + 0x%llX), thread %lu ===\n", record.ExceptionCode, record.ExceptionAddress, path,
                    static_cast<unsigned long long>(static_cast<const char*>(record.ExceptionAddress) - reinterpret_cast<const char*>(module)), GetCurrentThreadId());
            if (record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters >= 2) {
                fprintf(stderr, "%s of the address 0x%016llX\n",
                        record.ExceptionInformation[0] == 0   ? "read"
                        : record.ExceptionInformation[0] == 1 ? "write"
                                                              : "execution",
                        static_cast<unsigned long long>(record.ExceptionInformation[1]));
            }
            CaptureAndPrintStackTrace();
            // The system goes on as without this: the exit code stays that of the crash
            return EXCEPTION_CONTINUE_SEARCH;
        }

    }  // namespace

    void InstallCrashReport() {
        SetUnhandledExceptionFilter(&ReportCrash);
        // The debug CRT answers abort() and its own assertions with a window, and the process waits for a click nobody makes
        for (const int kind : {_CRT_ERROR, _CRT_ASSERT}) {
            _CrtSetReportMode(kind, _CRTDBG_MODE_FILE);
            _CrtSetReportFile(kind, _CRTDBG_FILE_STDERR);
        }
    }

#else

    void InstallCrashReport() {}

#endif

}  // namespace BECore::Tests
