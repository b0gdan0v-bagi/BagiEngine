#include "ControlLinkQuery.h"

#include <BECore/Utils/AsciiText.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr StringView kTokenParameter = "controlToken";
        constexpr StringView kAddressParameter = "control";
        constexpr StringView kClockParameter = "controlClock";
        constexpr StringView kManualClockValue = "manual";
        constexpr StringView kHostedValue = "host";
        constexpr StringView kScheme = "ws://";
        constexpr StringView kSecureScheme = "wss://";
        constexpr StringView kPageProtocol = "http:";
        constexpr StringView kSecurePageProtocol = "https:";
        /// Where a host mounts its gateway, and the link's path under it (tools/agentremote/CLAUDE.md)
        constexpr StringView kHostedPath = "/agent/link";
        /// What would make a host more than a host inside an address
        constexpr StringView kNotInAHost = "/\\@?#";
        /// The hosts a link's query may name: the bridge listens on IPv4 alone, so a link to `[::1]` would never come up
        constexpr Array<StringView, 2> kBridgeHosts = {"localhost", "127.0.0.1"};
        /// The hosts of an `http:` page that may dial its own
        constexpr Array<StringView, 3> kPageHosts = {"localhost", "127.0.0.1", "[::1]"};
        constexpr uint16_t kDefaultLinkPort = 8766;  // the page port of bagi_bridge.py
        constexpr size_t kMaxTokenBytes = 128;

        [[nodiscard]] bool IsToken(StringView text) {
            return !text.empty() && text.size() <= kMaxTokenBytes &&
                   eastl::all_of(text.begin(), text.end(), [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; });
        }

        /// Exactly one of @p hosts and at most a port: a user name, a longer host name and a backslash all fail that
        [[nodiscard]] bool IsAuthorityOf(StringView authority, Span<const StringView> hosts) {
            for (const StringView host : hosts) {
                if (authority.starts_with(host)) {
                    const StringView rest = authority.substr(host.size());
                    return rest.empty() || (rest.front() == ':' && AsciiText::IsPort(rest.substr(1)));
                }
            }
            return false;
        }

        /// A browser drops tabs and newlines before it parses an address and refuses a fragment, so only plain printable text is judged
        [[nodiscard]] bool IsLoopbackAddress(StringView address) {
            if (!address.starts_with(kScheme) || !eastl::all_of(address.begin(), address.end(), [](char c) { return c > ' ' && c <= '~' && c != '#'; })) {
                return false;
            }
            const StringView rest = address.substr(kScheme.size());
            return IsAuthorityOf(rest.substr(0, rest.find('/')), kBridgeHosts);
        }

        [[nodiscard]] bool IsBareHost(StringView host) {
            return !host.empty() && eastl::all_of(host.begin(), host.end(), [](char c) { return c > ' ' && c <= '~' && kNotInAHost.find(c) == StringView::npos; });
        }

    }  // namespace

    std::expected<Optional<ControlLinkSettings>, String> ParseControlLinkQuery(StringView query) {
        if (query.starts_with("?")) {
            query.remove_prefix(1);
        }
        Optional<StringView> token;
        Optional<StringView> address;
        Optional<StringView> clock;
        for (const StringView part : StringUtils::Split(query, '&')) {
            const size_t equals = part.find('=');
            const StringView name = part.substr(0, equals);
            Optional<StringView>* slot = name == kTokenParameter ? &token : name == kAddressParameter ? &address : name == kClockParameter ? &clock : nullptr;
            if (slot != nullptr && !*slot) {
                *slot = equals == StringView::npos ? StringView() : part.substr(equals + 1);
            }
        }

        if (!token) {
            if (address == kHostedValue && !clock) {
                ControlLinkSettings settings;
                settings.hosted = true;
                return Optional<ControlLinkSettings>(std::move(settings));
            }
            if (address || clock) {
                return std::unexpected(Format("control and controlClock need controlToken; only control={} goes without it, alone", kHostedValue));
            }
            return Optional<ControlLinkSettings>();
        }
        if (!IsToken(*token)) {
            return std::unexpected(Format("controlToken has to be 1 to {} of A-Z a-z 0-9 _ -", kMaxTokenBytes));
        }

        ControlLinkSettings settings;
        settings.token = String(*token);
        if (!address) {
            settings.address = Format("{}localhost:{}", kScheme, kDefaultLinkPort);
        } else if (AsciiText::IsPort(*address)) {
            settings.address = Format("{}localhost:{}", kScheme, *address);
        } else if (IsLoopbackAddress(*address)) {
            settings.address = String(*address);
        } else {
            return std::unexpected(String("control has to be a port or a ws:// address of localhost or 127.0.0.1"));
        }
        if (clock) {
            if (*clock != kManualClockValue) {
                return std::unexpected(Format("controlClock can only be {}", kManualClockValue));
            }
            settings.manualClock = true;
        }
        return Optional<ControlLinkSettings>(std::move(settings));
    }

    std::expected<String, String> HostedControlLinkAddress(StringView protocol, StringView host) {
        if (protocol == kSecurePageProtocol && IsBareHost(host)) {
            return Format("{}{}{}", kSecureScheme, host, kHostedPath);
        }
        if (protocol == kPageProtocol && IsAuthorityOf(host, kPageHosts)) {
            return Format("{}{}{}", kScheme, host, kHostedPath);
        }
        return std::unexpected(Format("control={} needs an https page, or an http page of the loopback", kHostedValue));
    }

}  // namespace BECore
