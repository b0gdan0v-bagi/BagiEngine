#include "HostAddress.h"

#include <BECore/Utils/AsciiText.h>

namespace BECore {

    Optional<HostPort> SplitHostPort(StringView authority) {
        size_t hostSize = 0;
        if (authority.starts_with('[')) {
            const size_t close = authority.find(']');
            if (close == StringView::npos) {
                return std::nullopt;
            }
            hostSize = close + 1;
        } else {
            const size_t colon = authority.find(':');
            hostSize = colon == StringView::npos ? authority.size() : colon;
        }

        HostPort split{authority.substr(0, hostSize), std::nullopt};
        const StringView rest = authority.substr(hostSize);
        if (rest.empty()) {
            return split;
        }
        if (!rest.starts_with(':')) {
            return std::nullopt;
        }
        split.port = AsciiText::ParsePort(rest.substr(1));
        if (!split.port) {
            return std::nullopt;
        }
        return split;
    }

    bool IsLoopbackHost(StringView host) {
        return AsciiText::EqualsIgnoreCase(host, "localhost") || host == "127.0.0.1" || host == "[::1]";
    }

}  // namespace BECore
