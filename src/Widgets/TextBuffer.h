#pragma once

#include <BECore/Text/Utf8.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /// Copies @p text into the non-empty @p buffer, cut as Utf8::CutToBytes cuts it to fit with its terminator; false and nothing
    /// written when the buffer already holds @p text
    inline bool CopyTextToBuffer(Span<char> buffer, StringView text) {
        if (text == StringView(buffer.data())) {
            return false;
        }
        const StringView cut = Utf8::CutToBytes(text, buffer.size() - 1);
        std::copy(cut.begin(), cut.end(), buffer.data());
        buffer[cut.size()] = '\0';
        return true;
    }

}  // namespace BECore
