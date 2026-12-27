#include "Environment.h"

#ifdef _WIN32
#include <BECore/File/File.h>
#include <BECore/Utils/WideText.h>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cstdlib>
#endif

namespace BECore {

#ifdef _WIN32
    namespace {

        /// A value of this many UTF-16 units, the zero included, is read without the heap
        constexpr size_t kInlineValueChars = 261;

    }  // namespace
#endif

    Optional<String> ReadEnvironmentVariable(const char* name) {
#ifdef _WIN32
        // The wide call: the narrow environment is in the ANSI code page
        const WideText wideName(name);
        SmallVector<wchar_t, kInlineValueChars> value(kInlineValueChars);
        for (;;) {
            // The length without the zero when the value fits, else the size it needs; another thread may grow it before the next try
            const DWORD length = GetEnvironmentVariableW(wideName.Get(), value.data(), static_cast<DWORD>(value.size()));
            if (length == 0) {
                return std::nullopt;
            }
            if (length < value.size()) {
                return WideToUtf8(value.data(), length);
            }
            value.resize(length);
        }
#else
        const char* const value = std::getenv(name);
        if (value == nullptr || value[0] == '\0') {
            return std::nullopt;
        }
        return String(value);
#endif
    }

}  // namespace BECore
