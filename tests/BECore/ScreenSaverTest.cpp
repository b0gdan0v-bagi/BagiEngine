#include <BECore/Device/Device.h>
#include <Common/EngineEnvironment.h>
#include <CoreSDL/SDLDeviceBackend.h>
#include <CoreSDL/SDLMainWindow.h>
#include <CoreSDL/ScopedHint.h>
#include <SDL3/SDL.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kWindowConfig = "config/SDLWindowConfig.xml";

    }  // namespace

    /// SDL's own switch on the dummy video driver, which keeps it without touching the display of the machine
    class ScreenSaverTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void TearDown() override {
            _window.Destroy();
        }

        void Start(bool hidden) {
            const ScopedHint driver(SDL_HINT_VIDEO_DRIVER, "dummy");
            _window.SetStartOptions(hidden, RenderBackendChoice::Auto);
            ASSERT_TRUE(_window.Initialize(kWindowConfig));
            ASSERT_STREQ(SDL_GetCurrentVideoDriver(), "dummy");
        }

    private:
        SDLMainWindow _window;
    };

    TEST_F(ScreenSaverTest, AHiddenWindowLetsTheDisplaySleep) {
        ASSERT_NO_FATAL_FAILURE(Start(true));
        EXPECT_TRUE(SDL_ScreenSaverEnabled());

        // The device asks for the screen by default, and an app may ask again
        Device device;
        device.SetBackend(New<SDLDeviceBackend>(false));
        EXPECT_TRUE(SDL_ScreenSaverEnabled());
        device.SetKeepScreenOn(true);
        EXPECT_TRUE(SDL_ScreenSaverEnabled());
    }

    TEST_F(ScreenSaverTest, AVisibleWindowKeepsTheDisplayOnUntilTheAppSaysOtherwise) {
        ASSERT_NO_FATAL_FAILURE(Start(false));
        EXPECT_FALSE(SDL_ScreenSaverEnabled());

        Device device;
        device.SetBackend(New<SDLDeviceBackend>(true));
        EXPECT_FALSE(SDL_ScreenSaverEnabled());
        device.SetKeepScreenOn(false);
        EXPECT_TRUE(SDL_ScreenSaverEnabled());
    }

    TEST_F(ScreenSaverTest, AHiddenWindowLeavesNoHintToTheNextOne) {
        ASSERT_NO_FATAL_FAILURE(Start(true));
        TearDown();
        ASSERT_NO_FATAL_FAILURE(Start(false));
        EXPECT_FALSE(SDL_ScreenSaverEnabled());
    }

}  // namespace BECore::Tests
