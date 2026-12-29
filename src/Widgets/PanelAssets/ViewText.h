#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /// An ISO timestamp as a list shows it: cut to the minute, the `T` between date and time a blank. The zone is not converted
    [[nodiscard]] inline String MinuteOfTimestamp(StringView iso) {
        constexpr size_t kMinutesEnd = 16;
        constexpr size_t kDateTimeSeparator = 10;
        String text(iso.substr(0, kMinutesEnd));
        if (text.size() > kDateTimeSeparator && text[kDateTimeSeparator] == 'T') {
            text[kDateTimeSeparator] = ' ';
        }
        return text;
    }

}  // namespace BECore
