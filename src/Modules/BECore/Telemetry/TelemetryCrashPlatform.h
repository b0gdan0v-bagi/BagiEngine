#pragma once

#include <BECore/Telemetry/TelemetryCrashHandler.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

/// What of the crash handler differs between systems (TelemetryCrashPlatformPosix.cpp, TelemetryCrashPlatformWindows.cpp)
namespace BECore::Detail {

    /// A report file that the handler writes, at the path PrepareCrashPath kept for the slot. Every call is async-signal-safe
    class CrashFile {
    public:
        explicit CrashFile(size_t slot);
        ~CrashFile();
        CrashFile(const CrashFile&) = delete;
        CrashFile& operator=(const CrashFile&) = delete;

        [[nodiscard]] bool IsOpen() const;
        void Write(StringView text);

        /// The calling thread's stack, one frame a line; nothing where the system gives none
        void WriteStack();

    private:
        intptr_t _handle;
    };

    /// Keeps a report's path in the form the handler opens it; false when it is too long. @p slot is below kTelemetryCrashReports
    [[nodiscard]] bool PrepareCrashPath(size_t slot, StringView path);

    /// Hooks the process's crashes, which call WriteCrashReport; false on a system without them (the web)
    [[nodiscard]] bool InstallCrashHooks();

    /// Gives back what InstallCrashHooks took, unless somebody has hooked over it since
    void RemoveCrashHooks();

    /// The load address and the build identifier of the program that holds the engine, for a later reading of a stack; empty when unknown
    [[nodiscard]] String DescribeCrashImage();

    /// Writes the report of the slot: what failed, what was prepared about the run, the stack and the last log lines. Async-signal-safe
    void WriteCrashReport(size_t slot, StringView kind, StringView reason);

}  // namespace BECore::Detail
