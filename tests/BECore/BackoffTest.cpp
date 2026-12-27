#include <BECore/Time/Backoff.h>
#include <chrono>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        using std::chrono::milliseconds;

    }  // namespace

    TEST(BackoffTest, DoublesUpToTheLimit) {
        Backoff<milliseconds> backoff(milliseconds{100}, milliseconds{700});
        EXPECT_EQ(backoff.Next(), milliseconds{100});
        EXPECT_EQ(backoff.Next(), milliseconds{200});
        EXPECT_EQ(backoff.Next(), milliseconds{400});
        EXPECT_EQ(backoff.Next(), milliseconds{700});
        EXPECT_EQ(backoff.Next(), milliseconds{700});
    }

    TEST(BackoffTest, ResetStartsOver) {
        Backoff<milliseconds> backoff(milliseconds{100}, milliseconds{700});
        static_cast<void>(backoff.Next());
        static_cast<void>(backoff.Next());
        backoff.Reset();
        EXPECT_EQ(backoff.Next(), milliseconds{100});
        EXPECT_EQ(backoff.Next(), milliseconds{200});
    }

    TEST(BackoffTest, AFirstWaitAtOrAboveTheLimitStaysAtTheLimit) {
        Backoff<milliseconds> atLimit(milliseconds{500}, milliseconds{500});
        EXPECT_EQ(atLimit.Next(), milliseconds{500});
        EXPECT_EQ(atLimit.Next(), milliseconds{500});

        Backoff<milliseconds> above(milliseconds{900}, milliseconds{500});
        EXPECT_EQ(above.Next(), milliseconds{500});
    }

    TEST(BackoffTest, ALimitAtTheEndOfTheTypeDoesNotOverflow) {
        constexpr int kLargest = std::numeric_limits<int>::max();
        Backoff<int> backoff(kLargest / 2 + 1, kLargest);
        EXPECT_EQ(backoff.Next(), kLargest / 2 + 1);
        EXPECT_EQ(backoff.Next(), kLargest);
        EXPECT_EQ(backoff.Next(), kLargest);
    }

}  // namespace BECore::Tests
