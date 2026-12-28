#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// The two parts of `host[:port]`. `host` borrows from the split text
    struct HostPort {
        /// As written, so it may be empty or hold what no name can; a bracketed literal keeps its brackets
        StringView host;
        Optional<uint16_t> port;
    };

    /**
     * @brief Splits `host[:port]`. Only the port is judged: the characters of the host are the caller's to check.
     *
     * nullopt for an unclosed `[`, anything but `:port` after `]`, and a port AsciiText::ParsePort() refuses (the empty one
     * included). Without brackets the host ends at the first `:`, so an IPv6 literal has to be bracketed.
     */
    [[nodiscard]] Optional<HostPort> SplitHostPort(StringView authority);

    /**
     * @brief Whether @p host (no port) names this machine: `localhost`, `127.0.0.1` or `[::1]`, in any letter case.
     *
     * The one rule of the module: a bearer token may cross to such a host in clear text, and a server of the loopback admits
     * such a `Host` and such an `Origin`. Widening it widens all of them.
     */
    [[nodiscard]] bool IsLoopbackHost(StringView host);

}  // namespace BECore
