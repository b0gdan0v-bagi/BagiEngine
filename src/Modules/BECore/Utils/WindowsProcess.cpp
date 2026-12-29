#include "WindowsProcess.h"

#if defined(SDL_PLATFORM_WINDOWS)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace BECore::WindowsProcess {

    void Handle::Reset(void* handle) {
        Close();
        _handle = handle == INVALID_HANDLE_VALUE ? nullptr : handle;
    }

    void Handle::Close() {
        if (_handle != nullptr) {
            CloseHandle(_handle);
            _handle = nullptr;
        }
    }

    bool OpenInheritedPipe(Handle& readEnd, Handle& writeEnd) {
        SECURITY_ATTRIBUTES inherited{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        HANDLE read = nullptr;
        HANDLE write = nullptr;
        if (!CreatePipe(&read, &write, &inherited, 0)) {
            return false;
        }
        SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
        readEnd.Reset(read);
        writeEnd.Reset(write);
        return true;
    }

    AttributeList::~AttributeList() {
        if (_list != nullptr) {
            DeleteProcThreadAttributeList(static_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(_list));
        }
    }

    bool AttributeList::Set(uintptr_t attribute, void* value, size_t bytes) {
        SIZE_T needed = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &needed);
        _storage.resize(needed);
        auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(_storage.data());
        if (!InitializeProcThreadAttributeList(list, 1, 0, &needed)) {
            return false;
        }
        _list = list;
        return UpdateProcThreadAttribute(list, 0, attribute, value, bytes, nullptr, nullptr) != FALSE;
    }

}  // namespace BECore::WindowsProcess

#endif
