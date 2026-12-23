#include <BECore/Telemetry/TelemetryCrashPlatform.h>
#include <SDL3/SDL_platform_defines.h>

#if defined(SDL_PLATFORM_WINDOWS)

#include <BECore/Telemetry/TelemetryCrashText.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace BECore::Detail {

    namespace {

        constexpr size_t kMaxPathUnits = 1024;
        constexpr DWORD kStackFrames = 62;
        constexpr size_t kMaxReasonBytes = 64;
        constexpr size_t kMaxFrameBytes = 32;
        constexpr uint32_t kHex = 16;

        // Process state: the exception filter gets no context of its own
        wchar_t g_paths[kTelemetryCrashReports][kMaxPathUnits];
        LPTOP_LEVEL_EXCEPTION_FILTER g_previous = nullptr;
        std::atomic<bool> g_reporting{false};

        LONG WINAPI OnException(EXCEPTION_POINTERS* info) {
            if (!g_reporting.exchange(true)) {
                TelemetryCrashText<kMaxReasonBytes> reason;
                reason.Append("exception 0x");
                reason.AppendNumber(info->ExceptionRecord->ExceptionCode, kHex, 8);
                WriteCrashReport(0, "exception", reason.View());
            }
            return g_previous != nullptr ? g_previous(info) : EXCEPTION_CONTINUE_SEARCH;
        }

    }  // namespace

    CrashFile::CrashFile(size_t slot) : _handle(reinterpret_cast<intptr_t>(::CreateFileW(g_paths[slot], GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr))) {}

    CrashFile::~CrashFile() {
        if (IsOpen()) {
            ::CloseHandle(reinterpret_cast<HANDLE>(_handle));
        }
    }

    bool CrashFile::IsOpen() const {
        return reinterpret_cast<HANDLE>(_handle) != INVALID_HANDLE_VALUE;
    }

    void CrashFile::Write(StringView text) {
        while (IsOpen() && !text.empty()) {
            DWORD written = 0;
            if (!::WriteFile(reinterpret_cast<HANDLE>(_handle), text.data(), static_cast<DWORD>(text.size()), &written, nullptr) || written == 0) {
                return;
            }
            text.remove_prefix(written);
        }
    }

    void CrashFile::WriteStack() {
        // Addresses alone: DbgHelp, which names them, is not safe in a crashing process
        void* frames[kStackFrames];
        const USHORT count = ::CaptureStackBackTrace(0, kStackFrames, frames, nullptr);
        for (USHORT i = 0; i < count; ++i) {
            TelemetryCrashText<kMaxFrameBytes> line;
            line.Append("0x");
            line.AppendNumber(reinterpret_cast<uintptr_t>(frames[i]), kHex);
            line.Append("\n");
            Write(line.View());
        }
    }

    bool PrepareCrashPath(size_t slot, StringView path) {
        const int units = ::MultiByteToWideChar(CP_UTF8, 0, path.data(), static_cast<int>(path.size()), g_paths[slot], static_cast<int>(kMaxPathUnits) - 1);
        if (units <= 0) {
            return false;
        }
        g_paths[slot][units] = L'\0';
        return true;
    }

    bool InstallCrashHooks() {
        g_reporting.store(false);
        g_previous = ::SetUnhandledExceptionFilter(&OnException);
        return true;
    }

    void RemoveCrashHooks() {
        const LPTOP_LEVEL_EXCEPTION_FILTER current = ::SetUnhandledExceptionFilter(g_previous);
        if (current != &OnException) {
            ::SetUnhandledExceptionFilter(current);
        }
    }

    String DescribeCrashImage() {
        HMODULE module = nullptr;
        constexpr DWORD kFlags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
        if (!::GetModuleHandleExW(kFlags, reinterpret_cast<LPCWSTR>(&DescribeCrashImage), &module)) {
            return {};
        }
        const auto* base = reinterpret_cast<const uint8_t*>(module);
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        const auto* headers = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
        // The time stamp and the size are the key a symbol server keeps a binary under
        return Format("0x{:x} {:08X}{:x}", static_cast<uint64_t>(reinterpret_cast<uintptr_t>(base)), static_cast<uint32_t>(headers->FileHeader.TimeDateStamp),
                      static_cast<uint32_t>(headers->OptionalHeader.SizeOfImage));
    }

}  // namespace BECore::Detail

#endif
