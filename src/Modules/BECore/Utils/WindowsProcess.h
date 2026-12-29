#pragma once

#include <BECore/Types/Types.h>
#include <SDL3/SDL_platform_defines.h>
#include <cstddef>
#include <cstdint>

#if defined(SDL_PLATFORM_WINDOWS)

/// What every caller of `CreateProcessW` in the engine holds. Private to those callers. No Windows type here: a header must not bring
/// `<windows.h>` in, so a handle is the `void*` that `HANDLE` is
namespace BECore::WindowsProcess {

    /// A handle closed with its owner
    class Handle {
    public:
        Handle() = default;
        Handle(const Handle&) = delete;
        Handle& operator=(const Handle&) = delete;
        ~Handle() {
            Close();
        }

        /// Takes @p handle over; `INVALID_HANDLE_VALUE` is kept as null. An empty owner leaves `GetLastError` as it is
        void Reset(void* handle);
        void Close();

        [[nodiscard]] void* Get() const {
            return _handle;
        }

    private:
        void* _handle = nullptr;
    };

    /// A pipe for an output of a program: the program may inherit @p writeEnd, this process alone keeps @p readEnd. False leaves `GetLastError`
    [[nodiscard]] bool OpenInheritedPipe(Handle& readEnd, Handle& writeEnd);

    /// The attribute list of a `STARTUPINFOEXW`, with one attribute
    class AttributeList {
    public:
        AttributeList() = default;
        AttributeList(const AttributeList&) = delete;
        AttributeList& operator=(const AttributeList&) = delete;
        ~AttributeList();

        /// Once per object. @p value is not copied: it lives until the program has started. False leaves `GetLastError`
        [[nodiscard]] bool Set(uintptr_t attribute, void* value, size_t bytes);

        /// The `LPPROC_THREAD_ATTRIBUTE_LIST`, after `Set`
        [[nodiscard]] void* Get() const {
            return _list;
        }

    private:
        Vector<uint8_t> _storage;
        /// Null until the list in `_storage` is initialised
        void* _list = nullptr;
    };

}  // namespace BECore::WindowsProcess

#endif
