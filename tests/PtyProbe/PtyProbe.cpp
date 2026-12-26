// A plain Win32 console program the tests of the Windows pseudo console start: its first argument says what it does. It uses nothing of the engine,
// so what it reports is what the system gave a program. Every mode ends by itself, so a failed test leaves no process behind for long

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <cstdlib>
#include <cwchar>
#include <windows.h>

namespace {

    constexpr DWORD kLifetimeMs = 60'000;
    constexpr DWORD kSizePollMs = 20;
    constexpr int kTextLimit = 8192;
    constexpr int kFloodLine = 64;
    constexpr int kFloodPiece = 4096;
    constexpr int kUsageExit = 2;

    void Write(const wchar_t* text) {
        DWORD written = 0;
        WriteConsoleW(GetStdHandle(STD_OUTPUT_HANDLE), text, static_cast<DWORD>(wcslen(text)), &written, nullptr);
    }

    /// A line of its own, `name[value]`
    void Report(const wchar_t* name, const wchar_t* value) {
        Write(name);
        Write(L"[");
        Write(value);
        Write(L"]\r\n");
    }

    void ReportEnvironment(const wchar_t* prefix) {
        wchar_t* const block = GetEnvironmentStringsW();
        const size_t length = wcslen(prefix);
        for (const wchar_t* entry = block; *entry != L'\0'; entry += wcslen(entry) + 1) {
            if (_wcsnicmp(entry, prefix, length) == 0) {
                Report(L"var", entry);
            }
        }
        FreeEnvironmentStringsW(block);
    }

    COORD WindowSize() {
        CONSOLE_SCREEN_BUFFER_INFO info{};
        GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info);
        return {static_cast<SHORT>(info.srWindow.Right - info.srWindow.Left + 1), static_cast<SHORT>(info.srWindow.Bottom - info.srWindow.Top + 1)};
    }

    void ReportSize(COORD size) {
        wchar_t text[64];
        swprintf_s(text, L"%dx%d", size.Y, size.X);
        Report(L"size", text);
    }

    void WatchSize() {
        COORD shown = WindowSize();
        ReportSize(shown);
        Write(L"ready\r\n");
        const ULONGLONG start = GetTickCount64();
        while (GetTickCount64() - start < kLifetimeMs) {
            const COORD size = WindowSize();
            if (size.X != shown.X || size.Y != shown.Y) {
                shown = size;
                ReportSize(shown);
            }
            Sleep(kSizePollMs);
        }
    }

    void Flood(size_t bytes) {
        wchar_t piece[kFloodPiece + 1];
        for (int i = 0; i < kFloodPiece; ++i) {
            piece[i] = (i + 1) % kFloodLine == 0 ? L'\n' : L'a';
        }
        piece[kFloodPiece] = L'\0';
        for (size_t written = 0; written < bytes; written += kFloodPiece) {
            Write(piece);
        }
        Write(L"\r\nflood-end\r\n");
    }

    /// Starts this program again, asleep and with no console, so that nothing but a job ends it
    bool SpawnSleeper() {
        wchar_t path[MAX_PATH];
        GetModuleFileNameW(nullptr, path, MAX_PATH);
        wchar_t line[MAX_PATH + 16];
        swprintf_s(line, L"\"%ls\" sleep", path);
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION child{};
        if (!CreateProcessW(path, line, nullptr, nullptr, FALSE, DETACHED_PROCESS, nullptr, nullptr, &startup, &child)) {
            return false;
        }
        wchar_t id[32];
        swprintf_s(id, L"%lu", child.dwProcessId);
        Report(L"child", id);
        CloseHandle(child.hThread);
        CloseHandle(child.hProcess);
        return true;
    }

    BOOL WINAPI IgnoreClose(DWORD event) {
        if (event == CTRL_CLOSE_EVENT) {
            // Returning would end the process
            Sleep(kLifetimeMs);
        }
        return TRUE;
    }

}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) {
        return kUsageExit;
    }
    const wchar_t* const mode = argv[1];
    const wchar_t* const value = argc > 2 ? argv[2] : L"";
    if (wcscmp(mode, L"print") == 0) {
        for (int i = 2; i < argc; ++i) {
            Report(L"arg", argv[i]);
        }
    } else if (wcscmp(mode, L"env") == 0) {
        ReportEnvironment(value);
    } else if (wcscmp(mode, L"cwd") == 0) {
        static wchar_t folder[kTextLimit];
        GetCurrentDirectoryW(kTextLimit, folder);
        Report(L"cwd", folder);
    } else if (wcscmp(mode, L"read") == 0) {
        Write(L"ready\r\n");
        static wchar_t line[kTextLimit];
        DWORD count = 0;
        if (!ReadConsoleW(GetStdHandle(STD_INPUT_HANDLE), line, kTextLimit - 1, &count, nullptr)) {
            return kUsageExit;
        }
        while (count > 0 && (line[count - 1] == L'\r' || line[count - 1] == L'\n')) {
            --count;
        }
        line[count] = L'\0';
        Report(L"got", line);
    } else if (wcscmp(mode, L"size") == 0) {
        WatchSize();
    } else if (wcscmp(mode, L"flood") == 0) {
        Flood(static_cast<size_t>(_wtoi64(value)));
    } else if (wcscmp(mode, L"exit") == 0) {
        Write(L"last-words\r\n");
        return _wtoi(value);
    } else if (wcscmp(mode, L"sleep") == 0) {
        Write(L"ready\r\n");
        Sleep(kLifetimeMs);
    } else if (wcscmp(mode, L"ignore-close") == 0) {
        SetConsoleCtrlHandler(IgnoreClose, TRUE);
        Write(L"ready\r\n");
        Sleep(kLifetimeMs);
    } else if (wcscmp(mode, L"spawn") == 0 || wcscmp(mode, L"spawn-exit") == 0) {
        if (!SpawnSleeper()) {
            return kUsageExit;
        }
        Write(L"ready\r\n");
        if (wcscmp(mode, L"spawn") == 0) {
            Sleep(kLifetimeMs);
        }
    } else {
        return kUsageExit;
    }
    return 0;
}
