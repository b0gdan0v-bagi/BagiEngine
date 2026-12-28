#include <Common/DriverPresence.h>
#include <gtest/gtest-spi.h>

namespace BECore::Tests {

    TEST(DriverPresenceTest, NoDriverIsAFailureOnlyAfterADriverWasSeen) {
        // Static: the statement of EXPECT_NONFATAL_FAILURE cannot reach a local
        static DriverPresence presence;
        presence = DriverPresence{};
        EXPECT_TRUE(presence.MayBeAbsent("fake"));
        presence.MarkSeen();
        EXPECT_NONFATAL_FAILURE(EXPECT_FALSE(presence.MayBeAbsent("fake")), "the fake driver was there earlier");
    }

}  // namespace BECore::Tests
