#include <SDL3/SDL_events.h>
#include <Widgets/Viewport/ViewportFingers.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr SDL_FingerID kFirst = 11;
        constexpr SDL_FingerID kSecond = 12;
        constexpr SDL_FingerID kThird = 13;
        constexpr SDL_TouchID kScreen = 7;
        constexpr SDL_WindowID kWindow = 3;
        constexpr Vec2 kOrigin{100.0f, 50.0f};
        constexpr Vec2 kSize{800.0f, 600.0f};
        constexpr float kTolerance = 1e-3f;

        SDL_Event FingerEvent(SDL_EventType type, SDL_FingerID id, float x, float y, SDL_TouchID touch = kScreen) {
            SDL_Event event{};
            event.tfinger.type = type;
            event.tfinger.touchID = touch;
            event.tfinger.fingerID = id;
            event.tfinger.windowID = kWindow;
            event.tfinger.x = x;
            event.tfinger.y = y;
            return event;
        }

        void ExpectVec(Vec2 expected, Vec2 actual) {
            EXPECT_NEAR(expected.x, actual.x, kTolerance);
            EXPECT_NEAR(expected.y, actual.y, kTolerance);
        }

        class ViewportFingersTest : public ::testing::Test {
        protected:
            void Feed(SDL_EventType type, SDL_FingerID id, float x, float y, SDL_TouchID touch = kScreen) {
                fingers.OnEvent(FingerEvent(type, id, x, y, touch), kOrigin, kSize);
            }

            ViewportFingers fingers;
        };

    }  // namespace

    TEST_F(ViewportFingersTest, ThePlaceIsTheNormalizedPositionOverTheViewportRect) {
        Feed(SDL_EVENT_FINGER_DOWN, kFirst, 0.5f, 0.25f);

        ASSERT_EQ(fingers.Count(), 1u);
        ExpectVec({100.0f + 400.0f, 50.0f + 150.0f}, fingers.Position(0));
    }

    TEST_F(ViewportFingersTest, TwoFingersAreInTheOrderOfArrivalAndEachMotionMovesOnlyItsFinger) {
        Feed(SDL_EVENT_FINGER_DOWN, kFirst, 0.0f, 0.0f);
        Feed(SDL_EVENT_FINGER_DOWN, kSecond, 1.0f, 1.0f);
        ASSERT_EQ(fingers.Count(), 2u);

        Feed(SDL_EVENT_FINGER_MOTION, kSecond, 0.5f, 0.5f);

        ExpectVec({100.0f, 50.0f}, fingers.Position(0));
        ExpectVec({500.0f, 350.0f}, fingers.Position(1));
    }

    TEST_F(ViewportFingersTest, WhenTheFirstFingerIsUpTheSecondBecomesTheFirst) {
        Feed(SDL_EVENT_FINGER_DOWN, kFirst, 0.0f, 0.0f);
        Feed(SDL_EVENT_FINGER_DOWN, kSecond, 1.0f, 1.0f);

        Feed(SDL_EVENT_FINGER_UP, kFirst, 0.0f, 0.0f);

        ASSERT_EQ(fingers.Count(), 1u);
        ExpectVec({900.0f, 650.0f}, fingers.Position(0));
    }

    TEST_F(ViewportFingersTest, ACancelledFingerIsGone) {
        Feed(SDL_EVENT_FINGER_DOWN, kFirst, 0.1f, 0.1f);

        Feed(SDL_EVENT_FINGER_CANCELED, kFirst, 0.1f, 0.1f);

        EXPECT_EQ(fingers.Count(), 0u);
    }

    TEST_F(ViewportFingersTest, AThirdFingerGetsNoPlaceAndTheOthersStay) {
        Feed(SDL_EVENT_FINGER_DOWN, kFirst, 0.0f, 0.0f);
        Feed(SDL_EVENT_FINGER_DOWN, kSecond, 1.0f, 0.0f);

        Feed(SDL_EVENT_FINGER_DOWN, kThird, 0.5f, 0.5f);
        Feed(SDL_EVENT_FINGER_MOTION, kThird, 0.6f, 0.6f);

        ASSERT_EQ(fingers.Count(), 2u);
        ExpectVec({100.0f, 50.0f}, fingers.Position(0));
        ExpectVec({900.0f, 50.0f}, fingers.Position(1));

        Feed(SDL_EVENT_FINGER_UP, kThird, 0.5f, 0.5f);
        EXPECT_EQ(fingers.Count(), 2u);
    }

    TEST_F(ViewportFingersTest, ATrackpadFingerAndAPenFingerAreNoFingers) {
        Feed(SDL_EVENT_FINGER_DOWN, kFirst, 0.5f, 0.5f, SDL_MOUSE_TOUCHID);
        Feed(SDL_EVENT_FINGER_DOWN, kSecond, 0.5f, 0.5f, SDL_PEN_TOUCHID);

        EXPECT_EQ(fingers.Count(), 0u);
    }

    TEST_F(ViewportFingersTest, AFingerWithNoWindowIsNoFinger) {
        SDL_Event event = FingerEvent(SDL_EVENT_FINGER_DOWN, kFirst, 0.5f, 0.5f);
        event.tfinger.windowID = 0;

        fingers.OnEvent(event, kOrigin, kSize);

        EXPECT_EQ(fingers.Count(), 0u);
    }

    TEST_F(ViewportFingersTest, TheUpOrTheMotionOfAnUnknownFingerChangesNothing) {
        Feed(SDL_EVENT_FINGER_DOWN, kFirst, 0.5f, 0.5f);

        Feed(SDL_EVENT_FINGER_UP, kSecond, 0.0f, 0.0f);
        Feed(SDL_EVENT_FINGER_MOTION, kSecond, 0.0f, 0.0f);

        ASSERT_EQ(fingers.Count(), 1u);
        ExpectVec({500.0f, 350.0f}, fingers.Position(0));
    }

    TEST_F(ViewportFingersTest, NonFiniteInputIsIgnored) {
        Feed(SDL_EVENT_FINGER_DOWN, kFirst, 0.5f, 0.5f);

        Feed(SDL_EVENT_FINGER_MOTION, kFirst, std::nanf(""), 0.0f);
        Feed(SDL_EVENT_FINGER_DOWN, kSecond, 0.0f, INFINITY);
        fingers.OnEvent(FingerEvent(SDL_EVENT_FINGER_MOTION, kFirst, 0.0f, 0.0f), Vec2{std::nanf(""), 0.0f}, kSize);

        ASSERT_EQ(fingers.Count(), 1u);
        ExpectVec({500.0f, 350.0f}, fingers.Position(0));
    }

    TEST_F(ViewportFingersTest, ClearForgetsEveryFinger) {
        Feed(SDL_EVENT_FINGER_DOWN, kFirst, 0.5f, 0.5f);
        Feed(SDL_EVENT_FINGER_DOWN, kSecond, 0.2f, 0.2f);

        fingers.Clear();

        EXPECT_EQ(fingers.Count(), 0u);
        ExpectVec({0.0f, 0.0f}, fingers.Position(0));
    }

    TEST_F(ViewportFingersTest, OtherEventsChangeNothing) {
        SDL_Event event{};
        event.type = SDL_EVENT_MOUSE_MOTION;

        fingers.OnEvent(event, kOrigin, kSize);

        EXPECT_EQ(fingers.Count(), 0u);
    }

}  // namespace BECore::Tests
