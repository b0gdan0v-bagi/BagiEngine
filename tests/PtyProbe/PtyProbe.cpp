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

    /// The arguments as this program got them, a line each in UTF-8, into the file @p path: the console would wrap a long one
    bool SaveArguments(const wchar_t* path, int count, wchar_t** arguments) {
        const HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            return false;
        }
        for (int i = 0; i < count; ++i) {
            static char line[kTextLimit];
            const int size = WideCharToMultiByte(CP_UTF8, 0, arguments[i], -1, line, kTextLimit, nullptr, nullptr);
            DWORD written = 0;
            if (size > 0) {
                line[size - 1] = '\n';
                WriteFile(file, line, static_cast<DWORD>(size), &written, nullptr);
            }
        }
        CloseHandle(file);
        return true;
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

    /// One key press as a line `k[vk,modifiers,character]`, the numbers in hex and the modifiers as letters of `CAS`
    void ReportKey(const KEY_EVENT_RECORD& key) {
        const DWORD state = key.dwControlKeyState;
        wchar_t text[64];
        swprintf_s(text, L"k[%x,%ls%ls%ls,%x]\r\n", key.wVirtualKeyCode, (state & (LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED)) != 0 ? L"C" : L"",
                   (state & (LEFT_ALT_PRESSED | RIGHT_ALT_PRESSED)) != 0 ? L"A" : L"", (state & SHIFT_PRESSED) != 0 ? L"S" : L"", key.uChar.UnicodeChar);
        Write(text);
    }

    /// What a program that reads input records is given: each key that goes down, and the mouse as a line `m[column,row,buttons,flags]`
    int ReadRecords() {
        const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
        // Without processed input Ctrl+C is a record like any other; the extended flags turn the console's own selection by mouse off
        SetConsoleMode(input, ENABLE_MOUSE_INPUT | ENABLE_EXTENDED_FLAGS);
        Write(L"ready\r\n");
        const ULONGLONG start = GetTickCount64();
        while (GetTickCount64() - start < kLifetimeMs) {
            INPUT_RECORD record{};
            DWORD count = 0;
            if (!ReadConsoleInputW(input, &record, 1, &count)) {
                return kUsageExit;
            }
            if (record.EventType == KEY_EVENT) {
                const WORD vk = record.Event.KeyEvent.wVirtualKeyCode;
                if (record.Event.KeyEvent.bKeyDown && vk != VK_SHIFT && vk != VK_CONTROL && vk != VK_MENU) {
                    ReportKey(record.Event.KeyEvent);
                }
            } else if (record.EventType == MOUSE_EVENT) {
                const MOUSE_EVENT_RECORD& mouse = record.Event.MouseEvent;
                wchar_t text[64];
                swprintf_s(text, L"m[%d,%d,%lx,%lx]\r\n", mouse.dwMousePosition.X, mouse.dwMousePosition.Y, mouse.dwButtonState, mouse.dwEventFlags);
                Write(text);
            }
        }
        return 0;
    }

    /// What a program that reads VT sequences is given, each UTF-16 unit in hex. @p request is written first: the modes it asks the terminal for
    int ReadSequences(const wchar_t* request) {
        const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
        const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
        DWORD outputMode = 0;
        GetConsoleMode(output, &outputMode);
        SetConsoleMode(output, outputMode | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
        SetConsoleMode(input, ENABLE_VIRTUAL_TERMINAL_INPUT);
        Write(request);
        Write(L"ready\r\n");
        const ULONGLONG start = GetTickCount64();
        while (GetTickCount64() - start < kLifetimeMs) {
            wchar_t units[256];
            DWORD count = 0;
            if (!ReadConsoleW(input, units, 256, &count, nullptr)) {
                return kUsageExit;
            }
            for (DWORD i = 0; i < count; ++i) {
                wchar_t text[16];
                swprintf_s(text, L"%02x ", units[i]);
                Write(text);
            }
        }
        return 0;
    }

    BOOL WINAPI ReportInterrupt(DWORD event) {
        if (event != CTRL_C_EVENT) {
            return FALSE;
        }
        Write(L"got-int\r\n");
        return TRUE;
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
    } else if (wcscmp(mode, L"args") == 0) {
        return argc > 2 && SaveArguments(value, argc - 3, argv + 3) ? 0 : kUsageExit;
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
    } else if (wcscmp(mode, L"keys") == 0) {
        return ReadRecords();
    } else if (wcscmp(mode, L"vt") == 0) {
        return ReadSequences(value);
    } else if (wcscmp(mode, L"interrupt") == 0) {
        SetConsoleCtrlHandler(ReportInterrupt, TRUE);
        Write(L"ready\r\n");
        Sleep(kLifetimeMs);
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
