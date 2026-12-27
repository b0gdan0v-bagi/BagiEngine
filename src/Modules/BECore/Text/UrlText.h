#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /// @p text for a part of a URL: the unreserved characters of RFC 3986 and those of @p keep stay, every other byte is `%XX` with
    /// upper-case digits. With nothing kept the result is one component: it adds no path segment, query or fragment; a path keeps `/`
    [[nodiscard]] String PercentEncode(StringView text, StringView keep = {});

}  // namespace BECore
