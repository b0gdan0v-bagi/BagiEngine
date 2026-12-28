#include <Common/Printers.h>
#include <RemoteControl/HostAddress.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    TEST(HostAddressTest, SplitsAHostFromItsPort) {
        struct Case {
            const char* text;
            const char* host;
            Optional<uint16_t> port;
        };
        const Case cases[] = {
            {"a.com", "a.com", std::nullopt},
            {"a.com:8080", "a.com", 8080},
            {"[::1]", "[::1]", std::nullopt},
            {"[::1]:80", "[::1]", 80},
            // The host is not judged here
            {"", "", std::nullopt},
            {":80", "", 80},
            {"user@a b:1", "user@a b", 1},
        };
        for (const Case& expected : cases) {
            SCOPED_TRACE(expected.text);
            const Optional<HostPort> split = SplitHostPort(expected.text);
            ASSERT_TRUE(split.has_value());
            EXPECT_EQ(split->host, StringView(expected.host));
            EXPECT_EQ(split->port.has_value(), expected.port.has_value());
            EXPECT_EQ(split->port.value_or(0), expected.port.value_or(0));
        }
    }

    TEST(HostAddressTest, RefusesAnOpenBracketAndAPortThatIsNone) {
        for (const char* text : {"[::1", "[::1]x", "[::1]80", "[::1]:", "h:", "h:0", "h:65536", "h:80x", "a:1:2", "::1"}) {
            SCOPED_TRACE(text);
            EXPECT_FALSE(SplitHostPort(text).has_value());
        }
    }

    TEST(HostAddressTest, NamesThisMachine) {
        for (const char* host : {"localhost", "LocalHost", "127.0.0.1", "[::1]"}) {
            EXPECT_TRUE(IsLoopbackHost(host)) << host;
        }
    }

    TEST(HostAddressTest, TakesNoOtherNameAsThisMachine) {
        for (const char* host : {"", "::1", "[::2]", "127.0.0.2", "127.0.0.1.evil.com", "localhost.evil.com", "localhost.", "localhost:80", " localhost"}) {
            EXPECT_FALSE(IsLoopbackHost(host)) << "'" << host << "'";
        }
    }

}  // namespace BECore::Tests
