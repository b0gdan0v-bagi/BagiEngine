#include <Common/Printers.h>
#include <RoomServer/RoomServerArgs.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using namespace std::chrono_literals;

        std::expected<RoomServerArgs, String> Parse(std::initializer_list<const char*> arguments) {
            Vector<const char*> argv = {"BagiRoomServer"};
            argv.insert(argv.end(), arguments.begin(), arguments.end());
            return ParseRoomServerArgs(static_cast<int>(argv.size()), argv.data());
        }

        /// The message of a failed parse (empty when it succeeded)
        String ErrorOf(std::initializer_list<const char*> arguments) {
            const auto parsed = Parse(arguments);
            return parsed ? String() : parsed.error();
        }

        constexpr ProfilerBuild kChromeBuild{.profiler = true, .tracy = false};
        constexpr ProfilerBuild kTracyBuild{.profiler = true, .tracy = true};
        constexpr ProfilerBuild kNoProfilerBuild{};

        std::expected<RoomServerArgs, String> ParseIn(ProfilerBuild build, std::initializer_list<const char*> arguments) {
            Vector<const char*> argv = {"BagiRoomServer"};
            argv.insert(argv.end(), arguments.begin(), arguments.end());
            return ParseRoomServerArgs(static_cast<int>(argv.size()), argv.data(), {}, build);
        }

        using Environment = Map<String, String>;

        std::expected<RoomServerArgs, String> ReadEnvironment(const Environment& environment) {
            return ReadRoomServerEnvironment([&environment](const char* name) -> const char* {
                const auto found = environment.find(name);
                return found != environment.end() ? found->second.c_str() : nullptr;
            });
        }

        /// The message of an environment that was refused (empty when it was taken)
        String EnvironmentErrorOf(const Environment& environment) {
            const auto read = ReadEnvironment(environment);
            return read ? String() : read.error();
        }

        /// The environment first, the command line over it (what LoadRoomServerArgs() does with the real one)
        std::expected<RoomServerArgs, String> ParseOver(const Environment& environment, std::initializer_list<const char*> arguments) {
            auto base = ReadEnvironment(environment);
            if (!base) {
                return base;
            }
            Vector<const char*> argv = {"BagiRoomServer"};
            argv.insert(argv.end(), arguments.begin(), arguments.end());
            return ParseRoomServerArgs(static_cast<int>(argv.size()), argv.data(), std::move(*base));
        }

    }  // namespace

    TEST(RoomServerArgsTest, NoArgumentsGiveTheDefaults) {
        const auto args = Parse({});
        ASSERT_TRUE(args.has_value());
        EXPECT_EQ(args->port, 8080);
        EXPECT_EQ(args->bind, SocketBind::AnyAddress);
        EXPECT_TRUE(args->origins.empty());
        EXPECT_EQ(args->maxConnections, RoomLimits::kMaxConnections);
        EXPECT_EQ(args->maxConnectionsPerAddress, 32u);
        EXPECT_EQ(args->computerDelay, RoomLimits::kComputerDelay);
        EXPECT_EQ(args->reconnectGrace, RoomLimits::kReconnectGrace);
        EXPECT_EQ(args->pingInterval, 20s);
        EXPECT_EQ(args->statsInterval, 30s);
        EXPECT_EQ(args->shutdownGrace, 1s);
        EXPECT_FALSE(args->testGames);
        EXPECT_FALSE(args->help);
    }

    TEST(RoomServerArgsTest, EveryFlagIsRead) {
        const auto args = Parse({"--port",
                                 "9001",
                                 "--bind",
                                 "loopback",
                                 "--origin",
                                 "https://a.example",
                                 "--max-connections",
                                 "100",
                                 "--max-per-address",
                                 "5",
                                 "--computer-delay-ms",
                                 "0",
                                 "--reconnect-grace-ms",
                                 "300",
                                 "--ping-interval-ms",
                                 "1500",
                                 "--stats-interval-ms",
                                 "2000",
                                 "--shutdown-grace-ms",
                                 "2500",
                                 "--test-games"});
        ASSERT_TRUE(args.has_value());
        EXPECT_EQ(args->port, 9001);
        EXPECT_EQ(args->bind, SocketBind::Loopback);
        ASSERT_EQ(args->origins.size(), 1u);
        EXPECT_EQ(args->origins[0], "https://a.example");
        EXPECT_EQ(args->maxConnections, 100u);
        EXPECT_EQ(args->maxConnectionsPerAddress, 5u);
        EXPECT_EQ(args->computerDelay, 0ms);
        EXPECT_EQ(args->reconnectGrace, 300ms);
        EXPECT_EQ(args->pingInterval, 1500ms);
        EXPECT_EQ(args->statsInterval, 2000ms);
        EXPECT_EQ(args->shutdownGrace, 2500ms);
        EXPECT_TRUE(args->testGames);
    }

    TEST(RoomServerArgsTest, StatsIntervalZeroTurnsTheLineOffAndNegativeIsAnError) {
        const auto args = Parse({"--stats-interval-ms", "0"});
        ASSERT_TRUE(args.has_value());
        EXPECT_EQ(args->statsInterval, 0ms);
        EXPECT_EQ(ToSettings(*args).statsLogInterval, 0ms);
        EXPECT_NE(ErrorOf({"--stats-interval-ms", "-5"}).find("--stats-interval-ms"), String::npos);
        EXPECT_NE(ErrorOf({"--stats-interval-ms", "often"}).find("often"), String::npos);
    }

    TEST(RoomServerArgsTest, ShutdownGraceIsZeroToAMinuteAndGoesToTheSettings) {
        EXPECT_EQ(ToSettings(RoomServerArgs{}).shutdownGrace, 1s);
        EXPECT_EQ(RoomServerSettings{}.shutdownGrace, 0ms) << "a test server stops at once unless it asks";

        const auto off = Parse({"--shutdown-grace-ms", "0"});
        ASSERT_TRUE(off.has_value());
        EXPECT_EQ(ToSettings(*off).shutdownGrace, 0ms);
        const auto longest = Parse({"--shutdown-grace-ms", "60000"});
        ASSERT_TRUE(longest.has_value());
        EXPECT_EQ(ToSettings(*longest).shutdownGrace, 60s);

        for (const char* bad : {"60001", "-1", "soon"}) {
            EXPECT_NE(ErrorOf({"--shutdown-grace-ms", bad}).find("--shutdown-grace-ms"), String::npos) << bad;
        }
    }

    TEST(RoomServerArgsTest, ToSettingsCarriesTheStatsInterval) {
        EXPECT_EQ(ToSettings(RoomServerArgs{}).statsLogInterval, 30s);
        const auto args = Parse({"--stats-interval-ms", "200"});
        ASSERT_TRUE(args.has_value());
        EXPECT_EQ(ToSettings(*args).statsLogInterval, 200ms);
        EXPECT_EQ(RoomServerSettings{}.statsLogInterval, 0ms) << "a test server logs no stats unless it asks";
    }

    TEST(RoomServerArgsTest, BindAnyAndPortZeroAndPerAddressZeroAreValid) {
        const auto args = Parse({"--bind", "any", "--port", "0", "--max-per-address", "0", "--ping-interval-ms", "0"});
        ASSERT_TRUE(args.has_value());
        EXPECT_EQ(args->bind, SocketBind::AnyAddress);
        EXPECT_EQ(args->port, 0);
        EXPECT_EQ(args->maxConnectionsPerAddress, 0u);
        EXPECT_EQ(args->pingInterval, 0ms);
    }

    TEST(RoomServerArgsTest, OriginIsRepeatableAndTakesTheWildcard) {
        const auto args = Parse({"--origin", "https://a.example", "--origin", "*", "--origin", "http://localhost:5173"});
        ASSERT_TRUE(args.has_value());
        ASSERT_EQ(args->origins.size(), 3u);
        EXPECT_EQ(args->origins[0], "https://a.example");
        EXPECT_EQ(args->origins[1], "*");
        EXPECT_EQ(args->origins[2], "http://localhost:5173");
    }

    TEST(RoomServerArgsTest, OriginThatCouldMatchNothingIsAnError) {
        for (const char* origin : {"", "example.com", "https://a.example/path", "https://", "https://a.example:0", "https://a.example:99999", "https://user@a.example", "https://a b.example"}) {
            const String error = ErrorOf({"--origin", origin});
            EXPECT_NE(error.find("--origin"), String::npos) << origin;
            EXPECT_NE(error.find(origin), String::npos) << origin;
        }
        EXPECT_TRUE(ErrorOf({"--origin", "https://a.example:8443"}).empty());
        EXPECT_TRUE(ErrorOf({"--origin", "http://localhost:5173"}).empty());
        EXPECT_TRUE(ErrorOf({"--origin", "null"}).empty());
        EXPECT_TRUE(ErrorOf({"--origin", "*"}).empty());
    }

    TEST(RoomServerArgsTest, HelpIsAFlagAndTheUsageNamesEveryFlag) {
        const auto args = Parse({"--help"});
        ASSERT_TRUE(args.has_value());
        EXPECT_TRUE(args->help);

        const String usage = GetRoomServerUsage().c_str();
        for (const char* flag : {"--port", "--bind", "--origin", "--max-connections", "--max-per-address", "--computer-delay-ms", "--reconnect-grace-ms", "--ping-interval-ms", "--stats-interval-ms",
                                 "--shutdown-grace-ms", "--trace=", "--profiler=", "--delete-account", "--test-games", "--help"}) {
            EXPECT_NE(usage.find(flag), String::npos) << flag;
        }
    }

    TEST(RoomServerArgsTest, UnknownFlagAndStrayWordAreErrors) {
        EXPECT_NE(ErrorOf({"--nope"}).find("--nope"), String::npos);
        EXPECT_NE(ErrorOf({"extra"}).find("extra"), String::npos);
        EXPECT_NE(ErrorOf({"--port=80"}).find("--port=80"), String::npos);
    }

    TEST(RoomServerArgsTest, MissingValueIsAnError) {
        for (const char* flag : {"--port", "--bind", "--origin", "--max-connections", "--max-per-address", "--computer-delay-ms", "--reconnect-grace-ms", "--ping-interval-ms", "--stats-interval-ms",
                                 "--shutdown-grace-ms"}) {
            const String error = ErrorOf({flag});
            EXPECT_NE(error.find("needs a value"), String::npos) << flag << ": " << error;
        }
    }

    TEST(RoomServerArgsTest, NumbersAreChecked) {
        EXPECT_FALSE(ErrorOf({"--port", "abc"}).empty());
        EXPECT_FALSE(ErrorOf({"--port", ""}).empty());
        EXPECT_FALSE(ErrorOf({"--port", "12x"}).empty());
        EXPECT_FALSE(ErrorOf({"--port", "1.5"}).empty());
        EXPECT_FALSE(ErrorOf({"--port", "-1"}).empty());
        EXPECT_FALSE(ErrorOf({"--port", "65536"}).empty());
        EXPECT_FALSE(ErrorOf({"--port", "99999999999999999999"}).empty());
        EXPECT_TRUE(ErrorOf({"--port", "65535"}).empty());
        EXPECT_FALSE(ErrorOf({"--max-connections", "0"}).empty());
        EXPECT_FALSE(ErrorOf({"--max-connections", "100000"}).empty());
        EXPECT_FALSE(ErrorOf({"--max-per-address", "-3"}).empty());
        EXPECT_FALSE(ErrorOf({"--computer-delay-ms", "-1"}).empty());
        EXPECT_FALSE(ErrorOf({"--reconnect-grace-ms", "999999999999"}).empty());
        EXPECT_FALSE(ErrorOf({"--ping-interval-ms", "soon"}).empty());
        EXPECT_NE(ErrorOf({"--port", "70000"}).find("70000"), String::npos) << "the message names the value";
    }

    TEST(RoomServerArgsTest, BadBindAndBadOriginAreErrors) {
        EXPECT_NE(ErrorOf({"--bind", "everywhere"}).find("everywhere"), String::npos);
        EXPECT_FALSE(ErrorOf({"--origin", ""}).empty());
        EXPECT_FALSE(ErrorOf({"--origin", "https://a b"}).empty());
        EXPECT_FALSE(ErrorOf({"--origin", String(500, 'a').c_str()}).empty());
    }

    TEST(RoomServerArgsTest, ToSettingsMapsTheValuesAndAlwaysUsesThePublicPolicy) {
        const auto args = Parse({"--port", "9001", "--bind", "loopback", "--origin", "https://a.example", "--origin", "*", "--max-connections", "100", "--max-per-address", "5", "--computer-delay-ms",
                                 "10", "--reconnect-grace-ms", "300", "--ping-interval-ms", "1500"});
        ASSERT_TRUE(args.has_value());
        const RoomServerSettings settings = ToSettings(*args);
        EXPECT_EQ(settings.port, 9001);
        EXPECT_EQ(settings.bind, SocketBind::Loopback);
        EXPECT_FALSE(settings.policy.loopbackOnly) << "the server checks the Origin list, not the loopback";
        ASSERT_EQ(settings.policy.allowedOrigins.size(), 2u);
        EXPECT_EQ(settings.policy.allowedOrigins[1], "*");
        EXPECT_TRUE(settings.policy.allowMissingOrigin);
        EXPECT_EQ(settings.hub.maxConnections, 100u);
        EXPECT_EQ(settings.maxConnections, 100u + kHandshakeConnectionReserve) << "the hub answers server_full before the transport refuses";
        EXPECT_EQ(settings.maxConnectionsPerAddress, 5u);
        EXPECT_EQ(settings.hub.timings.computerDelay, 10ms);
        EXPECT_EQ(settings.hub.timings.reconnectGrace, 300ms);
        EXPECT_EQ(settings.pingInterval, 1500ms);
    }

    TEST(RoomServerArgsTest, PerAddressRulesAndTheLobbyTimeoutHaveDefaultsFlagsAndVariables) {
        const RoomServerArgs defaults;
        EXPECT_EQ(defaults.maxRoomsPerAddress, RoomLimits::kMaxRoomsPerAddress);
        EXPECT_EQ(defaults.lobbyTimeout, RoomLimits::kLobbyTimeout);
        EXPECT_EQ(defaults.trustedProxyHops, 0u);
        const RoomServerSettings settings = ToSettings(defaults);
        EXPECT_EQ(settings.hub.maxRoomsPerAddress, RoomLimits::kMaxRoomsPerAddress);
        EXPECT_EQ(settings.hub.lobbyTimeout, RoomLimits::kLobbyTimeout);
        EXPECT_EQ(settings.policy.trustedProxyHops, 0u);

        const auto flags = Parse({"--max-rooms-per-address", "2", "--lobby-timeout-ms", "500", "--trusted-proxy-hops", "1"});
        ASSERT_TRUE(flags.has_value());
        EXPECT_EQ(flags->maxRoomsPerAddress, 2u);
        EXPECT_EQ(flags->lobbyTimeout, 500ms);
        EXPECT_EQ(flags->trustedProxyHops, 1u);
        const RoomServerSettings mapped = ToSettings(*flags);
        EXPECT_EQ(mapped.hub.maxRoomsPerAddress, 2u);
        EXPECT_EQ(mapped.hub.lobbyTimeout, 500ms);
        EXPECT_EQ(mapped.policy.trustedProxyHops, 1u);

        const auto variables = ReadEnvironment({{"BAGI_ROOMS_MAX_ROOMS_PER_ADDRESS", "3"}, {"BAGI_ROOMS_LOBBY_TIMEOUT_MS", "0"}, {"BAGI_ROOMS_TRUSTED_PROXY_HOPS", "2"}});
        ASSERT_TRUE(variables.has_value());
        EXPECT_EQ(variables->maxRoomsPerAddress, 3u);
        EXPECT_EQ(variables->lobbyTimeout, 0ms) << "0 turns the lobby timeout off";
        EXPECT_EQ(variables->trustedProxyHops, 2u);

        const auto over = ParseOver({{"BAGI_ROOMS_TRUSTED_PROXY_HOPS", "2"}}, {"--trusted-proxy-hops", "3"});
        ASSERT_TRUE(over.has_value());
        EXPECT_EQ(over->trustedProxyHops, 3u) << "the flag wins over the variable";
    }

    TEST(RoomServerArgsTest, PerAddressRulesAreRangeChecked) {
        for (const char* ok : {"0", "64"}) {
            EXPECT_TRUE(Parse({"--max-rooms-per-address", ok}).has_value()) << ok;
        }
        for (const char* bad : {"-1", "65", "many"}) {
            EXPECT_NE(ErrorOf({"--max-rooms-per-address", bad}).find("--max-rooms-per-address"), String::npos) << bad;
        }
        for (const char* ok : {"0", "86400000"}) {
            EXPECT_TRUE(Parse({"--lobby-timeout-ms", ok}).has_value()) << ok;
        }
        for (const char* bad : {"-1", "86400001", "soon"}) {
            EXPECT_NE(ErrorOf({"--lobby-timeout-ms", bad}).find("--lobby-timeout-ms"), String::npos) << bad;
        }
        for (const char* ok : {"0", "4"}) {
            EXPECT_TRUE(Parse({"--trusted-proxy-hops", ok}).has_value()) << ok;
        }
        for (const char* bad : {"-1", "5", "one"}) {
            EXPECT_NE(ErrorOf({"--trusted-proxy-hops", bad}).find("--trusted-proxy-hops"), String::npos) << bad;
        }
        const auto bad = ReadEnvironment({{"BAGI_ROOMS_TRUSTED_PROXY_HOPS", "9"}});
        ASSERT_FALSE(bad.has_value());
        EXPECT_NE(bad.error().find("BAGI_ROOMS_TRUSTED_PROXY_HOPS"), String::npos);
        EXPECT_FALSE(ErrorOf({"--lobby-timeout-ms"}).empty()) << "a flag without its value";
    }

    TEST(RoomServerArgsTest, TurnLimitIsOffByDefaultAndTakesAFlagAndAVariable) {
        EXPECT_EQ(RoomServerArgs{}.turnLimit, 0ms);
        EXPECT_EQ(ToSettings(RoomServerArgs{}).hub.timings.turnLimit, 0ms);

        const auto flag = Parse({"--turn-limit-ms", "30000"});
        ASSERT_TRUE(flag.has_value());
        EXPECT_EQ(ToSettings(*flag).hub.timings.turnLimit, 30s);

        const auto variable = ReadEnvironment({{"BAGI_ROOMS_TURN_LIMIT_MS", "45000"}});
        ASSERT_TRUE(variable.has_value());
        EXPECT_EQ(ToSettings(*variable).hub.timings.turnLimit, 45s);

        const auto over = ParseOver({{"BAGI_ROOMS_TURN_LIMIT_MS", "45000"}}, {"--turn-limit-ms", "0"});
        ASSERT_TRUE(over.has_value());
        EXPECT_EQ(over->turnLimit, 0ms) << "the flag wins over the variable, also to switch the limit off";

        const String usage = GetRoomServerUsage().c_str();
        EXPECT_NE(usage.find("--turn-limit-ms"), String::npos);
        EXPECT_NE(usage.find("BAGI_ROOMS_TURN_LIMIT_MS"), String::npos);
    }

    TEST(RoomServerArgsTest, TurnLimitIsRangeCheckedUpToTheLongestARoomTakes) {
        const auto longest = Parse({"--turn-limit-ms", "86400000"});
        ASSERT_TRUE(longest.has_value());
        EXPECT_EQ(longest->turnLimit, RoomLimits::kMaxTurnLimit) << "a limit the server takes is not cut by the room";
        for (const char* bad : {"-1", "86400001", "never"}) {
            EXPECT_NE(ErrorOf({"--turn-limit-ms", bad}).find("--turn-limit-ms"), String::npos) << bad;
            EXPECT_NE(EnvironmentErrorOf({{"BAGI_ROOMS_TURN_LIMIT_MS", bad}}).find("BAGI_ROOMS_TURN_LIMIT_MS"), String::npos) << bad;
        }
        EXPECT_NE(ErrorOf({"--turn-limit-ms"}).find("needs a value"), String::npos);
    }

    TEST(RoomServerArgsTest, TheHostsTurnLimitBoundsHaveDefaultsFlagsAndVariables) {
        const RoomServerSettings defaults = ToSettings(RoomServerArgs{});
        EXPECT_EQ(defaults.hub.minHostTurnLimit, RoomLimits::kMinHostTurnLimit);
        EXPECT_EQ(defaults.hub.maxHostTurnLimit, RoomLimits::kMaxTurnLimit);

        const auto flags = Parse({"--min-host-turn-limit-ms", "500", "--max-host-turn-limit-ms", "60000"});
        ASSERT_TRUE(flags.has_value());
        EXPECT_EQ(ToSettings(*flags).hub.minHostTurnLimit, 500ms);
        EXPECT_EQ(ToSettings(*flags).hub.maxHostTurnLimit, 60s);

        const Environment environment = {{"BAGI_ROOMS_MIN_HOST_TURN_LIMIT_MS", "2000"}, {"BAGI_ROOMS_MAX_HOST_TURN_LIMIT_MS", "90000"}};
        const auto variables = ParseOver(environment, {});
        ASSERT_TRUE(variables.has_value());
        EXPECT_EQ(ToSettings(*variables).hub.minHostTurnLimit, 2s);
        EXPECT_EQ(ToSettings(*variables).hub.maxHostTurnLimit, 90s);

        const auto over = ParseOver(environment, {"--max-host-turn-limit-ms", "30000"});
        ASSERT_TRUE(over.has_value());
        EXPECT_EQ(over->maxHostTurnLimit, 30s) << "the flag wins over the variable";
        EXPECT_EQ(over->minHostTurnLimit, 2s);

        const String usage = GetRoomServerUsage().c_str();
        for (const char* name : {"--min-host-turn-limit-ms", "--max-host-turn-limit-ms", "BAGI_ROOMS_MIN_HOST_TURN_LIMIT_MS", "BAGI_ROOMS_MAX_HOST_TURN_LIMIT_MS"}) {
            EXPECT_NE(usage.find(name), String::npos) << name;
        }
    }

    TEST(RoomServerArgsTest, TheHostsTurnLimitBoundsAreRangeChecked) {
        for (const char* flag : {"--min-host-turn-limit-ms", "--max-host-turn-limit-ms"}) {
            for (const char* bad : {"-1", "86400001", "never"}) {
                EXPECT_NE(ErrorOf({flag, bad}).find(flag), String::npos) << flag << " " << bad;
            }
            EXPECT_NE(ErrorOf({flag}).find("needs a value"), String::npos) << flag;
        }
        for (const char* variable : {"BAGI_ROOMS_MIN_HOST_TURN_LIMIT_MS", "BAGI_ROOMS_MAX_HOST_TURN_LIMIT_MS"}) {
            EXPECT_NE(EnvironmentErrorOf({{variable, "86400001"}}).find(variable), String::npos) << variable;
        }
        EXPECT_TRUE(ErrorOf({"--min-host-turn-limit-ms", "0"}).empty());
        EXPECT_TRUE(ErrorOf({"--min-host-turn-limit-ms", "86400000"}).empty()) << "the longest limit alone";
    }

    TEST(RoomServerArgsTest, AMaximumBelowTheMinimumStopsTheServerUnlessItIsZero) {
        const auto forbidding = Parse({"--max-host-turn-limit-ms", "0"});
        ASSERT_TRUE(forbidding.has_value()) << "0 lets no host choose, whatever the minimum";
        EXPECT_EQ(ToSettings(*forbidding).hub.maxHostTurnLimit, 0ms);
        EXPECT_TRUE(ErrorOf({"--min-host-turn-limit-ms", "5000", "--max-host-turn-limit-ms", "5000"}).empty()) << "one value is a range";

        // Against the default minimum, and against a given one; from flags and from variables
        const String fromFlags = ErrorOf({"--max-host-turn-limit-ms", "5000"});
        const auto fromVariables = ParseOver({{"BAGI_ROOMS_MIN_HOST_TURN_LIMIT_MS", "7000"}, {"BAGI_ROOMS_MAX_HOST_TURN_LIMIT_MS", "6999"}}, {});
        ASSERT_FALSE(fromVariables.has_value());
        for (const String& error : {fromFlags, fromVariables.error()}) {
            EXPECT_NE(error.find("--min-host-turn-limit-ms"), String::npos) << error;
            EXPECT_NE(error.find("--max-host-turn-limit-ms"), String::npos) << error;
        }

        EXPECT_TRUE(ParseOver({{"BAGI_ROOMS_MAX_HOST_TURN_LIMIT_MS", "5000"}}, {"--min-host-turn-limit-ms", "1000"}).has_value()) << "the merged result is judged";
    }

    TEST(RoomServerArgsTest, ToSettingsCarriesTheHealthPath) {
        const RoomServerSettings settings = ToSettings(RoomServerArgs{});
        EXPECT_EQ(settings.policy.healthPath, "/healthz");
        EXPECT_EQ(settings.policy.healthPath, kRoomServerHealthPath);
    }

    TEST(RoomServerArgsTest, EmptyEnvironmentGivesTheDefaults) {
        const auto args = ReadEnvironment({});
        ASSERT_TRUE(args.has_value());
        const RoomServerArgs defaults;
        EXPECT_EQ(args->port, defaults.port);
        EXPECT_EQ(args->bind, defaults.bind);
        EXPECT_TRUE(args->origins.empty());
        EXPECT_EQ(args->maxConnections, defaults.maxConnections);
        EXPECT_EQ(args->maxConnectionsPerAddress, defaults.maxConnectionsPerAddress);
        EXPECT_EQ(args->pingInterval, defaults.pingInterval);
        EXPECT_FALSE(args->testGames);
    }

    TEST(RoomServerArgsTest, EveryVariableIsRead) {
        const auto args = ReadEnvironment({{"PORT", "9001"},
                                           {"BAGI_ROOMS_BIND", "loopback"},
                                           {"BAGI_ROOMS_ORIGINS", "https://a.example"},
                                           {"BAGI_ROOMS_MAX_CONNECTIONS", "100"},
                                           {"BAGI_ROOMS_MAX_PER_ADDRESS", "0"},
                                           {"BAGI_ROOMS_COMPUTER_DELAY_MS", "10"},
                                           {"BAGI_ROOMS_RECONNECT_GRACE_MS", "300"},
                                           {"BAGI_ROOMS_PING_INTERVAL_MS", "1500"},
                                           {"BAGI_ROOMS_STATS_INTERVAL_MS", "2000"},
                                           {"BAGI_ROOMS_SHUTDOWN_GRACE_MS", "2500"},
                                           {"BAGI_ROOMS_TEST_GAMES", "1"}});
        ASSERT_TRUE(args.has_value());
        EXPECT_EQ(args->port, 9001);
        EXPECT_EQ(args->bind, SocketBind::Loopback);
        ASSERT_EQ(args->origins.size(), 1u);
        EXPECT_EQ(args->origins[0], "https://a.example");
        EXPECT_EQ(args->maxConnections, 100u);
        EXPECT_EQ(args->maxConnectionsPerAddress, 0u);
        EXPECT_EQ(args->computerDelay, 10ms);
        EXPECT_EQ(args->reconnectGrace, 300ms);
        EXPECT_EQ(args->pingInterval, 1500ms);
        EXPECT_EQ(args->statsInterval, 2000ms);
        EXPECT_EQ(args->shutdownGrace, 2500ms);
        EXPECT_TRUE(args->testGames);
    }

    TEST(RoomServerArgsTest, EmptyVariableIsUnset) {
        const auto args = ReadEnvironment({{"PORT", ""}, {"BAGI_ROOMS_BIND", ""}, {"BAGI_ROOMS_ORIGINS", ""}, {"BAGI_ROOMS_MAX_CONNECTIONS", ""}, {"BAGI_ROOMS_TEST_GAMES", ""}});
        ASSERT_TRUE(args.has_value());
        EXPECT_EQ(args->port, RoomServerArgs{}.port);
        EXPECT_EQ(args->bind, RoomServerArgs{}.bind);
        EXPECT_TRUE(args->origins.empty());
        EXPECT_FALSE(args->testGames);
    }

    TEST(RoomServerArgsTest, PortZeroPicksAFreePort) {
        const auto args = ReadEnvironment({{"PORT", "0"}});
        ASSERT_TRUE(args.has_value());
        EXPECT_EQ(args->port, 0);
    }

    TEST(RoomServerArgsTest, OriginsVariableIsAListWithBlanksAndEmptyItems) {
        const auto args = ReadEnvironment({{"BAGI_ROOMS_ORIGINS", " https://a.example , ,https://b.example:8443,, *"}});
        ASSERT_TRUE(args.has_value());
        ASSERT_EQ(args->origins.size(), 3u);
        EXPECT_EQ(args->origins[0], "https://a.example");
        EXPECT_EQ(args->origins[1], "https://b.example:8443");
        EXPECT_EQ(args->origins[2], "*");

        const auto onlyBlanks = ReadEnvironment({{"BAGI_ROOMS_ORIGINS", " , ,"}});
        ASSERT_TRUE(onlyBlanks.has_value());
        EXPECT_TRUE(onlyBlanks->origins.empty());
    }

    TEST(RoomServerArgsTest, BadVariableNamesTheVariable) {
        const Pair<const char*, const char*> bad[] = {
            {"PORT", "70000"},
            {"PORT", "abc"},
            {"BAGI_ROOMS_BIND", "everywhere"},
            {"BAGI_ROOMS_ORIGINS", "example.com"},
            {"BAGI_ROOMS_MAX_CONNECTIONS", "0"},
            {"BAGI_ROOMS_MAX_PER_ADDRESS", "-1"},
            {"BAGI_ROOMS_COMPUTER_DELAY_MS", "soon"},
            {"BAGI_ROOMS_RECONNECT_GRACE_MS", "999999999999"},
            {"BAGI_ROOMS_PING_INTERVAL_MS", "1.5"},
            {"BAGI_ROOMS_STATS_INTERVAL_MS", "-1"},
            {"BAGI_ROOMS_SHUTDOWN_GRACE_MS", "60001"},
            {"BAGI_ROOMS_TEST_GAMES", "yes"},
        };
        for (const auto& [name, value] : bad) {
            const String error = EnvironmentErrorOf({{name, value}});
            EXPECT_NE(error.find(name), String::npos) << name << "=" << value << ": " << error;
            EXPECT_NE(error.find(value), String::npos) << name << "=" << value << ": " << error;
        }
    }

    TEST(RoomServerArgsTest, OneBadItemOfTheOriginsListIsAnError) {
        const String error = EnvironmentErrorOf({{"BAGI_ROOMS_ORIGINS", "https://a.example,example.com"}});
        EXPECT_NE(error.find("BAGI_ROOMS_ORIGINS"), String::npos) << error;
        EXPECT_NE(error.find("example.com"), String::npos) << error;
    }

    TEST(RoomServerArgsTest, TestGamesVariableTakesOneZeroTrueFalse) {
        for (const char* on : {"1", "true"}) {
            const auto args = ReadEnvironment({{"BAGI_ROOMS_TEST_GAMES", on}});
            ASSERT_TRUE(args.has_value());
            EXPECT_TRUE(args->testGames) << on;
        }
        for (const char* off : {"0", "false"}) {
            const auto args = ReadEnvironment({{"BAGI_ROOMS_TEST_GAMES", off}});
            ASSERT_TRUE(args.has_value());
            EXPECT_FALSE(args->testGames) << off;
        }
    }

    TEST(RoomServerArgsTest, TheTicketSecretComesFromItsVariableByteForByte) {
        const auto unset = ReadEnvironment({});
        const auto empty = ReadEnvironment({{"BAGI_ROOMS_TICKET_SECRET", ""}});
        ASSERT_TRUE(unset.has_value() && empty.has_value());
        EXPECT_TRUE(ToSettings(*unset).ticketSecret.empty());
        EXPECT_TRUE(ToSettings(*empty).ticketSecret.empty());

        // The blanks are part of the secret: the page signs with them
        const String secret = String(" ") + String(RoomLimits::kMinTicketSecretBytes - 2, 's') + String("\n");
        const auto set = ParseOver({{"BAGI_ROOMS_TICKET_SECRET", secret}}, {"--port", "0"});
        ASSERT_TRUE(set.has_value());
        EXPECT_EQ(ToSettings(*set).ticketSecret, secret);
    }

    TEST(RoomServerArgsTest, AShortTicketSecretIsAnErrorThatDoesNotSayIt) {
        const String secret(RoomLimits::kMinTicketSecretBytes - 1, 'q');
        const String error = EnvironmentErrorOf({{"BAGI_ROOMS_TICKET_SECRET", secret}});
        EXPECT_NE(error.find("BAGI_ROOMS_TICKET_SECRET"), String::npos) << error;
        EXPECT_EQ(error.find("qqq"), String::npos) << error;
    }

    TEST(RoomServerArgsTest, TheDatabaseComesFromItsVariableOnly) {
        const auto set = ReadEnvironment({{"BAGI_ROOMS_DATABASE", "sqlite:/tmp/rooms.db"}});
        ASSERT_TRUE(set.has_value());
        EXPECT_EQ(set->database, "sqlite:/tmp/rooms.db");
        EXPECT_NE(ErrorOf({"--database", "sqlite:/tmp/rooms.db"}), "") << "a flag would show a password to everybody who can list the processes";
    }

    TEST(RoomServerArgsTest, AStoreThatCannotServeIsAnErrorThatNamesTheVariableAndNeverItsValue) {
        const String secret(RoomLimits::kMinTicketSecretBytes, 's');
        const auto error = [](const RoomServerArgs& args) {
            const auto store = MakeRoomServerStore(args);
            return store ? String() : store.error();
        };
        RoomServerArgs args;
        const auto none = MakeRoomServerStore(args);
        ASSERT_TRUE(none.has_value());
        EXPECT_EQ(none->get(), nullptr);

        // Without the secret, whatever the database; then databases that no build can use
        args.database = "sqlite:/home/hidden-word/rooms.db";
        EXPECT_NE(error(args).find("BAGI_ROOMS_TICKET_SECRET"), String::npos);
        Vector<String> messages = {error(args)};
        args.ticketSecret = secret;
        for (const char* database : {"mysql://hidden-word:pw@host/db", "hidden-word", "sqlite:"}) {
            args.database = database;
            messages.push_back(error(args));
        }
        for (const String& message : messages) {
            EXPECT_NE(message.find("BAGI_ROOMS_DATABASE"), String::npos) << message.c_str();
            EXPECT_EQ(message.find("hidden-word"), String::npos) << message.c_str();
        }
    }

#if BE_ROOMSTORE_SQLITE
    TEST(RoomServerArgsTest, ADeletionNeedsADatabaseAndNoTicketSecret) {
        RoomServerArgs args;
        args.deleteAccount = "00112233445566778899aabbccddeeff";
        const auto without = MakeRoomServerStore(args);
        ASSERT_FALSE(without.has_value());
        EXPECT_NE(without.error().find("BAGI_ROOMS_DATABASE"), String::npos);
        EXPECT_EQ(without.error().find(args.deleteAccount), String::npos);

        // Not opened here, so no file is made
        args.database = "sqlite:rooms.db";
        const auto store = MakeRoomServerStore(args);
        ASSERT_TRUE(store.has_value()) << store.error().c_str();
        EXPECT_NE(store->get(), nullptr);
    }
#endif

    TEST(RoomServerArgsTest, DeleteAccountTakesAnAccountIdAndNoMessageRepeatsWhatItGot) {
        const auto taken = Parse({"--delete-account", "00112233445566778899aabbccddeeff"});
        ASSERT_TRUE(taken.has_value()) << taken.error().c_str();
        EXPECT_EQ(taken->deleteAccount, "00112233445566778899aabbccddeeff");

        EXPECT_NE(ErrorOf({"--delete-account"}).find("--delete-account"), String::npos);
        for (const char* wrong : {"0011", "00112233445566778899AABBCCDDEEFF", "00112233445566778899aabbccddeefg"}) {
            const String message = ErrorOf({"--delete-account", wrong});
            EXPECT_NE(message.find("--delete-account"), String::npos) << wrong;
            EXPECT_EQ(message.find(wrong), String::npos) << wrong;
        }
        const String joined = ErrorOf({"--delete-account=00112233445566778899aabbccddeeff"});
        EXPECT_NE(joined, "");
        EXPECT_EQ(joined.find("00112233"), String::npos);
    }

    TEST(RoomServerArgsTest, FlagBeatsVariableBeatsDefault) {
        const Environment environment = {{"PORT", "9001"}, {"BAGI_ROOMS_BIND", "loopback"}, {"BAGI_ROOMS_PING_INTERVAL_MS", "1500"}};
        const auto args = ParseOver(environment, {"--port", "9002", "--max-per-address", "7"});
        ASSERT_TRUE(args.has_value());
        EXPECT_EQ(args->port, 9002) << "the flag wins over the variable";
        EXPECT_EQ(args->bind, SocketBind::Loopback) << "the variable wins over the default";
        EXPECT_EQ(args->pingInterval, 1500ms);
        EXPECT_EQ(args->maxConnectionsPerAddress, 7u) << "no variable: the flag over the default";
        EXPECT_EQ(args->maxConnections, RoomLimits::kMaxConnections) << "neither: the default";
    }

    TEST(RoomServerArgsTest, FlagOriginsReplaceTheOriginsOfTheEnvironment) {
        const Environment environment = {{"BAGI_ROOMS_ORIGINS", "https://env.example"}};
        const auto kept = ParseOver(environment, {});
        ASSERT_TRUE(kept.has_value());
        ASSERT_EQ(kept->origins.size(), 1u);
        EXPECT_EQ(kept->origins[0], "https://env.example");

        const auto replaced = ParseOver(environment, {"--origin", "https://a.example", "--origin", "https://b.example"});
        ASSERT_TRUE(replaced.has_value());
        ASSERT_EQ(replaced->origins.size(), 2u);
        EXPECT_EQ(replaced->origins[0], "https://a.example");
        EXPECT_EQ(replaced->origins[1], "https://b.example");
    }

    TEST(RoomServerArgsTest, ABadFlagStillFailsOverAGoodEnvironment) {
        const auto args = ParseOver({{"PORT", "9001"}}, {"--port", "abc"});
        ASSERT_FALSE(args.has_value());
        EXPECT_NE(args.error().find("--port"), String::npos);
    }

    TEST(RoomServerArgsTest, UsageNamesTheVariablesAndTheHealthPath) {
        const String usage = GetRoomServerUsage().c_str();
        for (const char* name : {"PORT",
                                 "BAGI_ROOMS_BIND",
                                 "BAGI_ROOMS_ORIGINS",
                                 "BAGI_ROOMS_MAX_CONNECTIONS",
                                 "BAGI_ROOMS_MAX_PER_ADDRESS",
                                 "BAGI_ROOMS_COMPUTER_DELAY_MS",
                                 "BAGI_ROOMS_RECONNECT_GRACE_MS",
                                 "BAGI_ROOMS_PING_INTERVAL_MS",
                                 "BAGI_ROOMS_STATS_INTERVAL_MS",
                                 "BAGI_ROOMS_SHUTDOWN_GRACE_MS",
                                 "BAGI_ROOMS_TEST_GAMES",
                                 "/healthz",
                                 "--max-rooms-per-address",
                                 "--lobby-timeout-ms",
                                 "--trusted-proxy-hops",
                                 "BAGI_ROOMS_MAX_ROOMS_PER_ADDRESS",
                                 "BAGI_ROOMS_LOBBY_TIMEOUT_MS",
                                 "BAGI_ROOMS_TRUSTED_PROXY_HOPS",
                                 "BAGI_ROOMS_TICKET_SECRET",
                                 "BAGI_ROOMS_DATABASE"}) {
            EXPECT_NE(usage.find(name), String::npos) << name;
        }
    }

    TEST(RoomServerArgsTest, TraceFlagRecordsAChromeTraceToTheFile) {
        const auto args = ParseIn(kChromeBuild, {"--trace=/tmp/server.json"});
        ASSERT_TRUE(args.has_value());
        EXPECT_EQ(args->profiler.backend, ProfilerBackendKind::ChromeTrace);
        EXPECT_EQ(args->profiler.tracePath, "/tmp/server.json");
    }

    TEST(RoomServerArgsTest, ProfilerChromeAloneRecordsWithoutAFile) {
        const auto args = ParseIn(kChromeBuild, {"--profiler=chrome"});
        ASSERT_TRUE(args.has_value());
        EXPECT_EQ(args->profiler.backend, ProfilerBackendKind::ChromeTrace);
        EXPECT_TRUE(args->profiler.tracePath.empty());
    }

    TEST(RoomServerArgsTest, NoProfilerFlagGivesTheBuildsDefault) {
        const auto chrome = ParseIn(kChromeBuild, {"--port", "0"});
        ASSERT_TRUE(chrome.has_value());
        EXPECT_EQ(chrome->profiler.backend, ProfilerBackendKind::None);
        const auto tracy = ParseIn(kTracyBuild, {});
        ASSERT_TRUE(tracy.has_value());
        EXPECT_EQ(tracy->profiler.backend, ProfilerBackendKind::Tracy);
        const auto plain = ParseIn(kNoProfilerBuild, {});
        ASSERT_TRUE(plain.has_value());
        EXPECT_EQ(plain->profiler.backend, ProfilerBackendKind::None);
    }

    TEST(RoomServerArgsTest, ProfilerFlagsThatCannotBeHonouredAreErrorsNamingTheFlag) {
        const auto error = [](ProfilerBuild build, std::initializer_list<const char*> arguments) {
            const auto parsed = ParseIn(build, arguments);
            return parsed ? String() : parsed.error();
        };
        EXPECT_NE(error(kChromeBuild, {"--trace=x.json", "--profiler=none"}).find("--trace="), String::npos);
        EXPECT_NE(error(kChromeBuild, {"--trace="}).find("--trace="), String::npos);
        EXPECT_NE(error(kChromeBuild, {"--profiler=nope"}).find("--profiler=nope"), String::npos);
        EXPECT_NE(error(kChromeBuild, {"--profiler=tracy"}).find("tracy"), String::npos);
        // a build without the profiler refuses the flag instead of recording nothing
        EXPECT_NE(error(kNoProfilerBuild, {"--trace=x.json"}).find("profiler"), String::npos);
        EXPECT_NE(error(kNoProfilerBuild, {"--profiler=none"}).find("profiler"), String::npos);
        EXPECT_EQ(error(kNoProfilerBuild, {"--port", "0"}), "");
    }

    TEST(RoomServerArgsTest, DefaultArgsGiveTheDefaultSettings) {
        const RoomServerSettings settings = ToSettings(RoomServerArgs{});
        const RoomServerSettings defaults{};
        EXPECT_EQ(settings.maxConnections, defaults.maxConnections);
        EXPECT_EQ(settings.hub.maxConnections, defaults.hub.maxConnections);
        EXPECT_EQ(settings.maxConnectionsPerAddress, defaults.maxConnectionsPerAddress);
        EXPECT_EQ(settings.pingInterval, defaults.pingInterval);
        EXPECT_EQ(settings.hub.timings.computerDelay, defaults.hub.timings.computerDelay);
        EXPECT_TRUE(settings.policy.allowedOrigins.empty());
    }

}  // namespace BECore::Tests
