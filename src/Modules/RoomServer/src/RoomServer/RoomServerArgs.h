#pragma once

#include <BECore/Profiler/ProfilerSettings.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <RoomServer/RoomServerSettings.h>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    /**
     * @brief What a room server executable is started with: a plain struct the caller fills (LoadRoomServerArgs(): the environment of a
     * hosting platform, then `argv` over it), turned into RoomServerSettings by ToSettings().
     */
    struct RoomServerArgs {
        uint16_t port = 8080;

        /// A public server binds every address; `loopback` is for a machine's own tests
        SocketBind bind = SocketBind::AnyAddress;

        /// The web pages that may connect (`scheme://host[:port]`); `*` is every page (for development only). Empty: no browser page, programs only
        Vector<String> origins;

        /// The connections the hub admits (the next one is closed with `server_full`); the transport allows 64 more for connections still in their handshake
        size_t maxConnections = RoomLimits::kMaxConnections;

        /// Open sockets of one client address; 0 is off (behind a proxy every client has the proxy's address)
        size_t maxConnectionsPerAddress = 32;

        /// Rooms that clients of one address may have at once; 0 is off (RoomHubSettings::maxRoomsPerAddress). Works with `maxConnectionsPerAddress` above 0 or
        /// `trustedProxyHops` above 0, which give the hub the address; with both off no per-address rule applies
        size_t maxRoomsPerAddress = RoomLimits::kMaxRoomsPerAddress;

        /// A lobby with no message but `ping` for this long is closed; 0 is off (RoomHubSettings::lobbyTimeout)
        std::chrono::milliseconds lobbyTimeout = RoomLimits::kLobbyTimeout;

        /// How many proxies of the host append to `X-Forwarded-For`: 0 reads the address of the socket, N takes the entry N places from the right (HandshakePolicy::trustedProxyHops)
        size_t trustedProxyHops = 0;

        std::chrono::milliseconds computerDelay = RoomLimits::kComputerDelay;
        std::chrono::milliseconds reconnectGrace = RoomLimits::kReconnectGrace;

        /// How long a person's seat that has to act may stay silent before a computer makes that one move (RoomTimings::turnLimit); 0 is off
        std::chrono::milliseconds turnLimit = RoomLimits::kTurnLimit;

        /// The bounds of the turn limit a host may ask for its room (RoomHubSettings::minHostTurnLimit, maxHostTurnLimit); a maximum of 0 lets no host
        /// choose. A maximum above 0 and below the minimum is refused by ParseRoomServerArgs(): every request above 0 would be
        std::chrono::milliseconds minHostTurnLimit = RoomLimits::kMinHostTurnLimit;
        std::chrono::milliseconds maxHostTurnLimit = RoomLimits::kMaxTurnLimit;

        /// 0 turns the liveness pings off (RoomServerSettings::pingInterval)
        std::chrono::milliseconds pingInterval{20'000};

        /// How often the server may log its number of connections and rooms when they changed (RoomServerSettings::statsLogInterval); 0 is off
        std::chrono::milliseconds statsInterval{30'000};

        /// On SIGTERM how long the server waits for its clients to end after the close 1001 before it stops anyway (RoomServerSettings::shutdownGrace); 0..60000, 0 is off
        std::chrono::milliseconds shutdownGrace{1000};

        /// Registers the demo games `cards` and `cards-leaky` (the negative control); the executable has no game without it
        bool testGames = false;

        /// RoomServerSettings::ticketSecret. Only `BAGI_ROOMS_TICKET_SECRET` sets it: a flag would show it to everybody who can list the processes
        String ticketSecret;

        /// Where the records of players are kept (MakeRoomStore()). Only `BAGI_ROOMS_DATABASE` sets it, as it may hold a password. Empty: the server keeps none
        String database;

        /// What `--delete-account` asked for: RunRoomServer() deletes what `database` keeps of this account and serves nothing. Empty: serve
        String deleteAccount;

        /// What `--trace=` and `--profiler=` asked for, or the build's default (none, Tracy in a Tracy build); RunRoomServer starts it before the server listens
        /// and writes the trace after every thread has been joined
        ProfilerSettings profiler;

        /// `--help` was given: print GetRoomServerUsage() and exit
        bool help = false;
    };

    /// Reads `argv[1..argc)` over @p base (the defaults, or what ReadRoomServerEnvironment() gave: a flag wins over it; `--origin` replaces the list of @p base).
    /// The profiler flags are resolved by ResolveProfilerSettings() against @p profilerBuild (a test passes another one); `profiler` is only ever set by them.
    /// The error is a message for the user (an unknown flag, a missing value, a number that is not one or out of range, a profiler flag the build cannot honour)
    [[nodiscard]] std::expected<RoomServerArgs, String> ParseRoomServerArgs(int argc, const char* const* argv, RoomServerArgs base = {}, ProfilerBuild profilerBuild = kProfilerBuild);

    /// Looks a variable up: its text, or null when it is not set (`std::getenv`, or a table in a test). Called only during the read, so a view is enough
    using RoomServerEnvironmentLookup = FunctionRef<const char*(const char*)>;

    /// What the environment of a hosting platform says: `PORT` and `BAGI_ROOMS_*` (the list is in GetRoomServerUsage()), the same ranges as the flags. An unset or empty
    /// variable is unset. The error names the variable, and never says the value of the ticket secret or of the database
    [[nodiscard]] std::expected<RoomServerArgs, String> ReadRoomServerEnvironment(RoomServerEnvironmentLookup lookup);

    /// What a server main starts from: the defaults, the environment over them (`std::getenv`), the command line over both
    [[nodiscard]] std::expected<RoomServerArgs, String> LoadRoomServerArgs(int argc, const char* const* argv);

    /// The text `--help` prints: every flag with its default
    [[nodiscard]] String GetRoomServerUsage();

    /**
     * @brief The store `args.database` names, not opened yet; null when it is empty.
     *
     * @return A message for the user that names the variable and never quotes its value: a database this build cannot use, one for a server without
     * the ticket secret (a deletion needs none), or `args.deleteAccount` without a database
     */
    [[nodiscard]] std::expected<UniquePtr<IRoomStore>, String> MakeRoomServerStore(const RoomServerArgs& args);

    /// The settings of a server for @p args, without a store (MakeRoomServerStore() makes it). The policy is always the public one (`Host` is not checked, `Origin` is matched against `args.origins`),
    /// also on the loopback
    [[nodiscard]] RoomServerSettings ToSettings(const RoomServerArgs& args);

}  // namespace BECore
