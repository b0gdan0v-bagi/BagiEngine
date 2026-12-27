#include "WideText.h"

#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace BECore {

    WideText::WideText(StringView text) {
        const int length = text.empty() ? 0 : MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
        _chars.resize(static_cast<size_t>(length) + 1, L'\0');
        if (length > 0) {
            MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), _chars.data(), length);
        }
    }

}  // namespace BECore

#endif
