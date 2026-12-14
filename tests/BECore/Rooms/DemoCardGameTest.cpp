#include <BECore/Rooms/FakeSeatedGame.h>
#include <RoomServer/DemoCardGame.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    // The text is part of the control protocol: a client shows it to its player
    TEST(DemoCardGameTest, ASeatOutOfRangeIsRefusedWithTheRangeOfTheTable) {
        DemoCardGame game;
        const auto result = StartText(game, 1, R"({"firstSeat":4})");
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().message, "'firstSeat' has to be an integer from 0 to 3");
    }

}  // namespace BECore::Tests
