#include <BECore/Application/ApplicationConfig.h>
#include <BECore/Application/ApplicationFabric.h>
#include <BECore/Logger/LogEvent.h>
#include <Common/LogRecorder.h>
#include <CoreSDL/SDL3ApplicationFabric.h>
#include <CoreSDL/SDLApplication.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kNoPathError = "ApplicationConfig: no path";

        // No path: the start stops before a window is made
        ApplicationConfig ConfigWithoutPath() {
            ApplicationConfig config;
            config._type = String(kSdlApplicationType.data(), kSdlApplicationType.size());
            return config;
        }

    }  // namespace

    TEST(SdlApplicationTest, WithoutAPathNothingStarts) {
        LogRecorder log;

        EXPECT_FALSE(CreateSdlApplication(ConfigWithoutPath()));
        LogEvent::Flush();

        EXPECT_NE(log.Find(LogLevel::Error, {kNoPathError}), nullptr);
    }

    // The only call of the deprecated route: an app may still make it until the next major release
#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(push)
#pragma warning(disable : 4996)
#else
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif

    TEST(SdlApplicationTest, TheDeprecatedFactoryStillStartsTheSdlType) {
        // This executable does not link the SDL module whole: naming the class brings its factory registration in
        const auto linked = New<SDL3ApplicationFabric>();
        LogRecorder log;

        EXPECT_FALSE(ApplicationFabric::GetInstance().Create(ConfigWithoutPath()));
        LogEvent::Flush();

        EXPECT_NE(log.Find(LogLevel::Error, {kNoPathError}), nullptr);
        EXPECT_EQ(log.Find(LogLevel::Error, {"unknown type"}), nullptr);
    }

#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#endif

}  // namespace BECore::Tests
