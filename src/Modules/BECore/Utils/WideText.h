#pragma once

#include <BECore/Types/Types.h>
#include <cstddef>

namespace BECore {

    /// UTF-8 text as the UTF-16 with a terminating zero that the wide Windows calls take; a text of a path's length stays off the heap.
    /// No Windows type here, so a header of any platform may include it; defined on Windows only
    class WideText {
    public:
        explicit WideText(StringView text);

        [[nodiscard]] const wchar_t* Get() const {
            return _chars.data();
        }

        /// The number of UTF-16 units, the terminating zero not counted
        [[nodiscard]] size_t Size() const {
            return _chars.size() - 1;
        }

    private:
        /// The path length `File.cpp` keeps inline, and the zero: its calls take no heap for such a path
        static constexpr size_t kInlineChars = 513;

        SmallVector<wchar_t, kInlineChars> _chars;
    };

}  // namespace BECore
