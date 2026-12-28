#include <Common/LogRecorder.h>
#include <CoreSDL/SDLUtils.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// What the shipped config/SDLWindowConfig.xml asks for
        constexpr SDL_WindowFlags kShippedFlags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN | SDL_WINDOW_MAXIMIZED | SDL_WINDOW_HIGH_PIXEL_DENSITY;

        bool Has(SDL_WindowFlags flags, SDL_WindowFlags flag) {
            return (flags & flag) != 0;
        }

    }  // namespace

    TEST(SDLWindowFlagsTest, SpacesAroundANameAndEmptyPartsAreNotPartOfTheList) {
        LogRecorder log;
        EXPECT_EQ(SDLUtils::ParseWindowFlags(" SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN || "), SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"window flag"}), 0u);
    }

    TEST(SDLWindowFlagsTest, AnUnknownNameIsNamedInAWarningAndTheKnownOnesStay) {
        LogRecorder log;
        EXPECT_EQ(SDLUtils::ParseWindowFlags("SDL_WINDOW_RESIZEABLE|SDL_WINDOW_VULKAN"), SDL_WINDOW_VULKAN);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"window flag", "'SDL_WINDOW_RESIZEABLE'"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"window flag"}), 1u);
    }

    TEST(SDLWindowFlagsTest, AutoLeavesTheFlagsOfTheConfig) {
        EXPECT_EQ(SDLUtils::ApplyStartOptions(kShippedFlags, {}), kShippedFlags);
        EXPECT_EQ(SDLUtils::ApplyStartOptions(SDL_WINDOW_RESIZABLE, {}), SDL_WINDOW_RESIZABLE);
    }

    TEST(SDLWindowFlagsTest, HeadlessTakesVulkanOutAndNothingElse) {
        const SDL_WindowFlags flags = SDLUtils::ApplyStartOptions(kShippedFlags, {.headless = true});
        EXPECT_FALSE(Has(flags, SDL_WINDOW_VULKAN));
        EXPECT_EQ(flags, kShippedFlags & ~SDL_WINDOW_VULKAN);
    }

    TEST(SDLWindowFlagsTest, HiddenHidesAndFixesTheOutputSize) {
        const SDL_WindowFlags flags = SDLUtils::ApplyStartOptions(kShippedFlags, {.hidden = true});
        EXPECT_TRUE(Has(flags, SDL_WINDOW_HIDDEN));
        // Nothing for the user to see or to take the focus from
        EXPECT_TRUE(Has(flags, SDL_WINDOW_BORDERLESS));
        EXPECT_TRUE(Has(flags, SDL_WINDOW_NOT_FOCUSABLE));
        EXPECT_TRUE(Has(flags, SDL_WINDOW_UTILITY));
        EXPECT_FALSE(Has(flags, SDL_WINDOW_MAXIMIZED));
        EXPECT_FALSE(Has(flags, SDL_WINDOW_HIGH_PIXEL_DENSITY));
        EXPECT_TRUE(Has(flags, SDL_WINDOW_RESIZABLE));
        EXPECT_TRUE(Has(flags, SDL_WINDOW_VULKAN));
    }

    TEST(SDLWindowFlagsTest, AHiddenOrHeadlessWindowIsNeverFullScreenOrMinimized) {
        constexpr SDL_WindowFlags kAsked = SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MINIMIZED;
        for (const WindowStartOptions& options : {WindowStartOptions{.hidden = true}, WindowStartOptions{.headless = true}}) {
            const SDL_WindowFlags flags = SDLUtils::ApplyStartOptions(kShippedFlags | kAsked, options);
            EXPECT_FALSE(Has(flags, kAsked)) << "hidden " << options.hidden << ", headless " << options.headless;
        }
        EXPECT_EQ(SDLUtils::ApplyStartOptions(kShippedFlags | kAsked, {}), kShippedFlags | kAsked);
    }

    TEST(SDLWindowFlagsTest, TheSdlGpuBackendDropsVulkanAndTheVulkanBackendAddsIt) {
        EXPECT_FALSE(Has(SDLUtils::ApplyStartOptions(kShippedFlags, {.backend = RenderBackendChoice::SdlGpu}), SDL_WINDOW_VULKAN));
        EXPECT_TRUE(Has(SDLUtils::ApplyStartOptions(SDL_WINDOW_RESIZABLE, {.backend = RenderBackendChoice::Vulkan}), SDL_WINDOW_VULKAN));
        EXPECT_EQ(SDLUtils::ApplyStartOptions(kShippedFlags, {.backend = RenderBackendChoice::Vulkan}), kShippedFlags);
    }

    TEST(SDLWindowFlagsTest, TheSdlGpuApiBackendTakesTheViewOfThePlatformsDriver) {
        const SDL_WindowFlags shipped = SDLUtils::ApplyStartOptions(kShippedFlags, {.backend = RenderBackendChoice::SdlGpuApi});
        const SDL_WindowFlags bare = SDLUtils::ApplyStartOptions(SDL_WINDOW_RESIZABLE, {.backend = RenderBackendChoice::SdlGpuApi});
#if defined(SDL_PLATFORM_APPLE)
        EXPECT_EQ(shipped, kShippedFlags & ~SDL_WINDOW_VULKAN);
        EXPECT_EQ(bare, SDL_WINDOW_RESIZABLE);
#else
        EXPECT_EQ(shipped, kShippedFlags);
        EXPECT_EQ(bare, SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN);
#endif
    }

    TEST(SDLWindowFlagsTest, AConfigThatNamesTheSdlGpuRendererStartsTheWindowForItAndAnExplicitChoiceStays) {
        EXPECT_EQ(SDLUtils::WindowBackendFor(RenderBackendChoice::Auto, true), RenderBackendChoice::SdlGpuApi);
        EXPECT_EQ(SDLUtils::WindowBackendFor(RenderBackendChoice::Auto, false), RenderBackendChoice::Auto);
        for (const RenderBackendChoice explicitChoice : {RenderBackendChoice::Vulkan, RenderBackendChoice::SdlGpu, RenderBackendChoice::Software}) {
            EXPECT_EQ(SDLUtils::WindowBackendFor(explicitChoice, true), explicitChoice);
        }

        // A Mac without a Vulkan driver gets a window it can make: the shipped flags lose the Vulkan one for this run
        const SDL_WindowFlags flags = SDLUtils::ApplyStartOptions(kShippedFlags, {.backend = SDLUtils::WindowBackendFor(RenderBackendChoice::Auto, true)});
#if defined(SDL_PLATFORM_APPLE)
        EXPECT_FALSE(Has(flags, SDL_WINDOW_VULKAN));
#else
        EXPECT_TRUE(Has(flags, SDL_WINDOW_VULKAN));
#endif
    }

    TEST(SDLWindowFlagsTest, TheSoftwareBackendLeavesTheFlagsOfTheConfig) {
        EXPECT_EQ(SDLUtils::ApplyStartOptions(kShippedFlags, {.backend = RenderBackendChoice::Software}), kShippedFlags);
    }

    TEST(SDLWindowFlagsTest, HeadlessWinsOverTheVulkanBackend) {
        EXPECT_FALSE(Has(SDLUtils::ApplyStartOptions(kShippedFlags, {.headless = true, .backend = RenderBackendChoice::Vulkan}), SDL_WINDOW_VULKAN));
    }

    TEST(SDLWindowFlagsTest, HiddenWithAGpuBackendCombines) {
        const SDL_WindowFlags flags = SDLUtils::ApplyStartOptions(kShippedFlags, {.hidden = true, .backend = RenderBackendChoice::SdlGpu});
        EXPECT_EQ(flags, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN | SDL_WINDOW_BORDERLESS | SDL_WINDOW_NOT_FOCUSABLE | SDL_WINDOW_UTILITY);
    }

}  // namespace BECore::Tests
