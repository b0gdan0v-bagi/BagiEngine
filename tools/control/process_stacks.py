"""Prints the threads of another process: what an app that did not exit was doing. Standard library only.

    python process_stacks.py <pid>

Windows: the CPU time of the process twice, a second apart (a hang keeps it still, a slow exit moves it), then the stack of every
thread through dbghelp, with the symbols of the .pdb next to the executable; each thread is suspended while it is walked. macOS: the
output of `sample`. Elsewhere: one line saying there is no tool. It runs as a process of its own (AppProcess.stop): walking a broken
process may crash or hang the walker, which must not take the caller with it.
"""

import argparse
import ctypes
import os
import subprocess
import sys
import time

CPU_SAMPLE_SECONDS = 1.0
MAX_FRAMES = 64
NO_TOOL_LINE = "no tool to read the threads of a process on this platform"


def has_tool() -> bool:
    return sys.platform in ("win32", "darwin")


if sys.platform == "win32":
    from ctypes import wintypes

    PROCESS_QUERY_INFORMATION = 0x0400
    PROCESS_VM_READ = 0x0010
    THREAD_SUSPEND_RESUME = 0x0002
    THREAD_GET_CONTEXT = 0x0008
    THREAD_QUERY_INFORMATION = 0x0040
    TH32CS_SNAPTHREAD = 0x00000004
    INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value
    INVALID_SUSPEND_COUNT = 0xFFFFFFFF
    SYMOPT_UNDNAME = 0x00000002
    SYMOPT_DEFERRED_LOADS = 0x00000004
    SYMOPT_LOAD_LINES = 0x00000010
    SYMOPT_FAIL_CRITICAL_ERRORS = 0x00000200
    IMAGE_FILE_MACHINE_AMD64 = 0x8664
    ADDR_MODE_FLAT = 3
    CONTEXT_AMD64_FULL = 0x0010000B
    CONTEXT_SIZE = 1232  # the x64 CONTEXT, which must start on a 16-byte boundary
    CONTEXT_ALIGNMENT = 16
    CONTEXT_FLAGS_OFFSET = 0x30
    CONTEXT_RSP_OFFSET = 0x98
    CONTEXT_RBP_OFFSET = 0xA0
    CONTEXT_RIP_OFFSET = 0xF8
    MAX_SYMBOL_NAME = 512
    MAX_PATH_CHARS = 32768
    FILETIME_PER_SECOND = 10_000_000

    class THREADENTRY32(ctypes.Structure):
        _fields_ = [
            ("dwSize", wintypes.DWORD),
            ("cntUsage", wintypes.DWORD),
            ("th32ThreadID", wintypes.DWORD),
            ("th32OwnerProcessID", wintypes.DWORD),
            ("tpBasePri", wintypes.LONG),
            ("tpDeltaPri", wintypes.LONG),
            ("dwFlags", wintypes.DWORD),
        ]

    class ADDRESS64(ctypes.Structure):
        _fields_ = [("Offset", ctypes.c_uint64), ("Segment", wintypes.WORD), ("Mode", ctypes.c_int)]

    class STACKFRAME64(ctypes.Structure):
        _fields_ = [
            ("AddrPC", ADDRESS64),
            ("AddrReturn", ADDRESS64),
            ("AddrFrame", ADDRESS64),
            ("AddrStack", ADDRESS64),
            ("AddrBStore", ADDRESS64),
            ("FuncTableEntry", ctypes.c_void_p),
            ("Params", ctypes.c_uint64 * 4),
            ("Far", wintypes.BOOL),
            ("Virtual", wintypes.BOOL),
            ("Reserved", ctypes.c_uint64 * 3),
            ("KdHelp", ctypes.c_uint64 * 14),  # KDHELP64, which only a kernel debugger fills
        ]

    class SYMBOL_INFO(ctypes.Structure):
        _fields_ = [
            ("SizeOfStruct", wintypes.ULONG),
            ("TypeIndex", wintypes.ULONG),
            ("Reserved", ctypes.c_uint64 * 2),
            ("Index", wintypes.ULONG),
            ("Size", wintypes.ULONG),
            ("ModBase", ctypes.c_uint64),
            ("Flags", wintypes.ULONG),
            ("Value", ctypes.c_uint64),
            ("Address", ctypes.c_uint64),
            ("Register", wintypes.ULONG),
            ("Scope", wintypes.ULONG),
            ("Tag", wintypes.ULONG),
            ("NameLen", wintypes.ULONG),
            ("MaxNameLen", wintypes.ULONG),
            ("Name", ctypes.c_char * 1),
        ]

    def _libraries() -> tuple[ctypes.WinDLL, ctypes.WinDLL]:
        """kernel32 and dbghelp with every signature declared: the default int would cut a 64-bit handle or address."""
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        dbghelp = ctypes.WinDLL("dbghelp", use_last_error=True)
        handle, dword, boolean, address = wintypes.HANDLE, wintypes.DWORD, wintypes.BOOL, ctypes.c_uint64
        filetime = ctypes.POINTER(wintypes.FILETIME)
        entry = ctypes.POINTER(THREADENTRY32)
        signatures = {
            kernel32: {
                "OpenProcess": (handle, [dword, boolean, dword]),
                "OpenThread": (handle, [dword, boolean, dword]),
                "CloseHandle": (boolean, [handle]),
                "GetProcessTimes": (boolean, [handle, filetime, filetime, filetime, filetime]),
                "QueryFullProcessImageNameW": (boolean, [handle, dword, wintypes.LPWSTR, ctypes.POINTER(dword)]),
                "CreateToolhelp32Snapshot": (handle, [dword, dword]),
                "Thread32First": (boolean, [handle, entry]),
                "Thread32Next": (boolean, [handle, entry]),
                "SuspendThread": (dword, [handle]),
                "ResumeThread": (dword, [handle]),
                "GetThreadContext": (boolean, [handle, ctypes.c_void_p]),
                "GetThreadDescription": (ctypes.c_long, [handle, ctypes.POINTER(ctypes.c_void_p)]),
                "LocalFree": (ctypes.c_void_p, [ctypes.c_void_p]),
                "K32GetModuleFileNameExW": (dword, [handle, ctypes.c_void_p, wintypes.LPWSTR, dword]),
            },
            dbghelp: {
                "SymSetOptions": (dword, [dword]),
                "SymInitializeW": (boolean, [handle, wintypes.LPCWSTR, boolean]),
                "SymCleanup": (boolean, [handle]),
                "SymFunctionTableAccess64": (ctypes.c_void_p, [handle, address]),
                "SymGetModuleBase64": (address, [handle, address]),
                "SymFromAddr": (boolean, [handle, address, ctypes.POINTER(address), ctypes.POINTER(SYMBOL_INFO)]),
                "StackWalk64": (boolean, [dword, handle, handle, ctypes.POINTER(STACKFRAME64), ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p]),
            },
        }
        for library, functions in signatures.items():
            for name, (restype, argtypes) in functions.items():
                function = getattr(library, name)
                function.restype = restype
                function.argtypes = argtypes
        return kernel32, dbghelp

    def _cpu_seconds(kernel32: ctypes.WinDLL, process: int) -> float:
        created, exited, kernel, user = (wintypes.FILETIME() for _ in range(4))
        if not kernel32.GetProcessTimes(process, ctypes.byref(created), ctypes.byref(exited), ctypes.byref(kernel), ctypes.byref(user)):
            raise ctypes.WinError(ctypes.get_last_error())
        return sum((part.dwHighDateTime << 32) + part.dwLowDateTime for part in (kernel, user)) / FILETIME_PER_SECOND

    def _thread_ids(kernel32: ctypes.WinDLL, pid: int) -> list[int]:
        snapshot = kernel32.CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0)
        if snapshot == INVALID_HANDLE_VALUE:
            raise ctypes.WinError(ctypes.get_last_error())
        try:
            entry = THREADENTRY32()
            entry.dwSize = ctypes.sizeof(entry)
            ids = []
            found = kernel32.Thread32First(snapshot, ctypes.byref(entry))
            while found:
                if entry.th32OwnerProcessID == pid:
                    ids.append(entry.th32ThreadID)
                found = kernel32.Thread32Next(snapshot, ctypes.byref(entry))
            return ids
        finally:
            kernel32.CloseHandle(snapshot)

    def _thread_name(kernel32: ctypes.WinDLL, thread: int) -> str:
        text = ctypes.c_void_p()
        if kernel32.GetThreadDescription(thread, ctypes.byref(text)) < 0 or not text.value:
            return ""
        try:
            return ctypes.wstring_at(text.value)
        finally:
            kernel32.LocalFree(text)

    def _frame_text(kernel32: ctypes.WinDLL, dbghelp: ctypes.WinDLL, process: int, address: int) -> str:
        """`module!symbol+0x10`; what cannot be resolved stays a number."""
        module = "?"
        base = dbghelp.SymGetModuleBase64(process, address)
        if base:
            path = ctypes.create_unicode_buffer(MAX_PATH_CHARS)
            if kernel32.K32GetModuleFileNameExW(process, base, path, MAX_PATH_CHARS):
                module = os.path.basename(path.value)
        buffer = ctypes.create_string_buffer(ctypes.sizeof(SYMBOL_INFO) + MAX_SYMBOL_NAME)
        symbol = ctypes.cast(buffer, ctypes.POINTER(SYMBOL_INFO))
        symbol.contents.SizeOfStruct = ctypes.sizeof(SYMBOL_INFO)
        symbol.contents.MaxNameLen = MAX_SYMBOL_NAME
        displacement = ctypes.c_uint64()
        if not dbghelp.SymFromAddr(process, address, ctypes.byref(displacement), symbol):
            return f"{module}!0x{address:x}"
        name = ctypes.string_at(ctypes.addressof(buffer) + SYMBOL_INFO.Name.offset).decode("utf-8", errors="replace")
        return f"{module}!{name}+0x{displacement.value:x}"

    def _walk(kernel32: ctypes.WinDLL, dbghelp: ctypes.WinDLL, process: int, thread: int) -> list[str]:
        """The frames of a suspended thread, the innermost first."""
        storage = ctypes.create_string_buffer(CONTEXT_SIZE + CONTEXT_ALIGNMENT)
        context = (ctypes.addressof(storage) + CONTEXT_ALIGNMENT - 1) & ~(CONTEXT_ALIGNMENT - 1)
        ctypes.c_uint32.from_address(context + CONTEXT_FLAGS_OFFSET).value = CONTEXT_AMD64_FULL
        if not kernel32.GetThreadContext(thread, context):
            return [f"(no context: error {ctypes.get_last_error()})"]
        frame = STACKFRAME64()
        for field, offset in ((frame.AddrPC, CONTEXT_RIP_OFFSET), (frame.AddrFrame, CONTEXT_RBP_OFFSET), (frame.AddrStack, CONTEXT_RSP_OFFSET)):
            field.Offset = ctypes.c_uint64.from_address(context + offset).value
            field.Mode = ADDR_MODE_FLAT
        function_table = ctypes.cast(dbghelp.SymFunctionTableAccess64, ctypes.c_void_p)
        module_base = ctypes.cast(dbghelp.SymGetModuleBase64, ctypes.c_void_p)
        lines: list[str] = []
        while len(lines) < MAX_FRAMES:
            if not dbghelp.StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, thread, ctypes.byref(frame), context, None, function_table, module_base, None) or not frame.AddrPC.Offset:
                break
            lines.append(_frame_text(kernel32, dbghelp, process, frame.AddrPC.Offset))
        return lines

    def _print_windows(pid: int) -> None:
        kernel32, dbghelp = _libraries()
        process = kernel32.OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, False, pid)
        if not process:
            raise ctypes.WinError(ctypes.get_last_error())
        try:
            before = _cpu_seconds(kernel32, process)
            time.sleep(CPU_SAMPLE_SECONDS)
            print(f"CPU time of process {pid}: {before:.2f} s, {CPU_SAMPLE_SECONDS:g} s later {_cpu_seconds(kernel32, process):.2f} s", flush=True)
            image = ctypes.create_unicode_buffer(MAX_PATH_CHARS)
            length = wintypes.DWORD(MAX_PATH_CHARS)
            folder = os.path.dirname(image.value) if kernel32.QueryFullProcessImageNameW(process, 0, image, ctypes.byref(length)) else None
            dbghelp.SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES | SYMOPT_FAIL_CRITICAL_ERRORS)
            if not dbghelp.SymInitializeW(process, folder, True):
                # A process that is ending has lost the list of its modules: that is the finding, not a failure of the walker
                print(f"no stacks, the modules of process {pid} cannot be read (error {ctypes.get_last_error()}): it is ending", flush=True)
                return
            try:
                for thread_id in _thread_ids(kernel32, pid):
                    thread = kernel32.OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, False, thread_id)
                    if not thread:
                        print(f"thread {thread_id}: cannot open (error {ctypes.get_last_error()})", flush=True)
                        continue
                    try:
                        name = _thread_name(kernel32, thread)
                        print(f"thread {thread_id}{f' {name}' if name else ''}:", flush=True)
                        if kernel32.SuspendThread(thread) == INVALID_SUSPEND_COUNT:
                            print(f"    (cannot suspend: error {ctypes.get_last_error()})", flush=True)
                            continue
                        try:
                            for line in _walk(kernel32, dbghelp, process, thread):
                                print(f"    {line}", flush=True)
                        finally:
                            kernel32.ResumeThread(thread)
                    finally:
                        kernel32.CloseHandle(thread)
            finally:
                dbghelp.SymCleanup(process)
        finally:
            kernel32.CloseHandle(process)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("pid", type=int)
    args = parser.parse_args()
    sys.stdout.reconfigure(errors="replace")
    if sys.platform == "win32":
        _print_windows(args.pid)
    elif sys.platform == "darwin":
        return subprocess.run(["sample", str(args.pid), "1", "-mayDie"], check=False).returncode
    else:
        print(NO_TOOL_LINE)
    return 0


if __name__ == "__main__":
    sys.exit(main())
