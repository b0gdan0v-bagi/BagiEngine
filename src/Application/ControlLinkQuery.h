#pragma once

#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /// What a page needs to dial the other end of the control link (.claude/rules/control-web-link.md): the bridge of this machine, or the gateway of
    /// the page's own host (the hosted mode)
    struct ControlLinkSettings {
        /// A `ws://` address of the loopback for the bridge; in the hosted mode HostedControlLinkAddress(), empty until the page has filled it
        String address;
        /// The secret of the bridge: never logged. The hosted mode has none
        String token;
        bool manualClock = false;
        /// The gateway knows the user from the session of the page's host, so the hello has no token
        bool hosted = false;
    };

    /**
     * @brief Reads the link's parameters from the query of a page's address (`location.search`, with or without its `?`).
     *
     * `controlToken` is the switch of the bridge, `control=host` without it that of the hosted mode: without either there is nothing to dial. The values
     * are taken as written (no percent-decoding), the first of a repeated parameter counts, and other parameters are the page's own. The query is
     * untrusted (anyone can craft a link to a page), so it can name only an address of the loopback: whoever holds the other end drives the game. The
     * error is a message for the log and holds no value of the query.
     */
    [[nodiscard]] std::expected<Optional<ControlLinkSettings>, String> ParseControlLinkQuery(StringView query);

    /**
     * @brief The address a page in the hosted mode dials, from its `location.protocol` and `location.host`.
     *
     * Always the page's own host and a constant path, so a crafted link chooses neither. Without TLS only a loopback host is dialled: the session cookie
     * goes with the upgrade. The error is a message for the log.
     */
    [[nodiscard]] std::expected<String, String> HostedControlLinkAddress(StringView protocol, StringView host);

}  // namespace BECore
