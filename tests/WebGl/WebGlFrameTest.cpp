#include <BECore/RefCounted/New.h>
#include <Common/EngineEnvironment.h>
#include <CoreSDL/SDLMainWindow.h>
#include <SDL3/SDL_video.h>
#include <WebGl/WebGlTestSupport.h>

namespace BECore::Tests {

    namespace {

        // Not square, so that a swapped width and height shows
        constexpr uint32_t kWidth = 64;
        constexpr uint32_t kHeight = 48;
        constexpr uint32_t kOtherWidth = 32;
        constexpr uint32_t kOtherHeight = 40;
        const Color kBackground{40, 90, 200, 255};

        void ExpectFrameOfColour(const PixelBuffer& image, uint32_t width, uint32_t height, const Color& colour) {
            EXPECT_EQ(image.width, width);
            EXPECT_EQ(image.height, height);
            EXPECT_EQ(image.rgba.size(), size_t{width} * height * kPixelChannels);
            ExpectPixel(image, 0, 0, colour);
            ExpectPixel(image, width - 1, height - 1, colour);
        }

        // Asks for a capture whose answer goes to @p answer. True when it came at once
        bool AskForCapture(WebGlRendererBackend& backend, Optional<CaptureResult>& answer) {
            backend.RequestCapture([&answer](CaptureResult result) { answer = std::move(result); });
            return answer.has_value();
        }

        // What the canvas holds, read before the page shows it: its rows start at the bottom
        PixelBuffer ReadCanvas(uint32_t width, uint32_t height) {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            return ReadBoundFramebuffer(width, height);
        }

    }  // namespace

    TEST(WebGlFrameTest, AnEmptyFrameIsTheColourOfBeginFrameAtTheSizeAskedFor) {
        WithWebGlBackend(kWidth, kHeight, [](WebGlRendererBackend& backend) {
            EXPECT_EQ(backend.GetOutputWidth(), static_cast<float>(kWidth));
            EXPECT_EQ(backend.GetOutputHeight(), static_cast<float>(kHeight));
            ExpectFrameOfColour(CaptureFrame(backend, kBackground, [] {}), kWidth, kHeight, kBackground);
        });
    }

    TEST(WebGlFrameTest, AnOffscreenBackendLetsTheDisplaySleep) {
        WithWebGlBackend(kWidth, kHeight, [](WebGlRendererBackend&) { EXPECT_TRUE(SDL_ScreenSaverEnabled()); });
    }

    // A colour goes to linear light and the sRGB back buffer encodes it again: dark and middle values show a missing step
    TEST(WebGlFrameTest, EveryFrameKeepsItsColourThroughTheSrgbBackBuffer) {
        WithWebGlBackend(kWidth, kHeight, [](WebGlRendererBackend& backend) {
            for (const Color& colour : {Color{128, 128, 128, 255}, Color{8, 30, 60, 255}, Color{255, 0, 200, 255}}) {
                ExpectFrameOfColour(CaptureFrame(backend, colour, [] {}), kWidth, kHeight, colour);
            }
        });
    }

    TEST(WebGlFrameTest, ACaptureWithoutAStartedBackendAnswersAnError) {
        const IntrusivePtr<WebGlRendererBackend> fresh = New<WebGlRendererBackend>();
        Optional<CaptureResult> before;
        ASSERT_TRUE(AskForCapture(*fresh, before));
        EXPECT_FALSE(before->has_value());
    }

    TEST(WebGlFrameTest, ANewerCaptureRequestAnswersThePendingOneWithAnError) {
        WithWebGlBackend(kWidth, kHeight, [](WebGlRendererBackend& backend) {
            Optional<CaptureResult> replaced;
            EXPECT_FALSE(AskForCapture(backend, replaced));
            const PixelBuffer image = CaptureFrame(backend, kBackground, [] {});
            ASSERT_TRUE(replaced);
            EXPECT_FALSE(replaced->has_value());
            ExpectPixel(image, 0, 0, kBackground);
        });
    }

    // The canvas hands the second start the context object of the first
    TEST(WebGlFrameTest, ABackendDestroyedInTheMiddleOfAFrameStartsAgain) {
        WithWebGlBackend(kWidth, kHeight, [](WebGlRendererBackend& backend) {
            CaptureFrame(backend, kBackground, [] {});
            backend.BeginFrame(kBackground);
            Optional<CaptureResult> pending;
            EXPECT_FALSE(AskForCapture(backend, pending));
            backend.Destroy();
            ASSERT_TRUE(pending);
            EXPECT_FALSE(pending->has_value());
            EXPECT_EQ(backend.GetOutputWidth(), 0.0f);
            Optional<CaptureResult> after;
            ASSERT_TRUE(AskForCapture(backend, after));
            EXPECT_FALSE(after->has_value());

            // Calls a stopped backend takes without reaching GL, which has no context
            backend.BeginFrame(kBackground);
            backend.Present();
            backend.Destroy();

            const Color colour{200, 60, 20, 255};
            ASSERT_TRUE(backend.InitializeOffscreen(kOtherWidth, kOtherHeight));
            backend.Present();  // no frame is open
            backend.BeginFrame(kBackground);
            // The second BeginFrame() keeps the frame and names its colour
            ExpectFrameOfColour(CaptureFrame(backend, colour, [] {}), kOtherWidth, kOtherHeight, colour);
        });
    }

    TEST(WebGlFrameTest, InAWindowTheFrameIsShownInTheCanvasAndTheBackBufferFollowsTheSize) {
        EngineEnvironment::EnsureCoreServices();
        SDLMainWindow window;
        ASSERT_TRUE(window.Initialize("config/SDLWindowConfig.xml"));
        const IntrusivePtr<WebGlRendererBackend> backend = New<WebGlRendererBackend>();
        ASSERT_TRUE(backend->Initialize(window));
        ASSERT_TRUE(SDL_SetWindowSize(window.GetSDLWindow(), static_cast<int>(kWidth), static_cast<int>(kHeight)));
        int width = 0;
        int height = 0;
        ASSERT_TRUE(SDL_GetWindowSizeInPixels(window.GetSDLWindow(), &width, &height));
        const auto pixelWidth = static_cast<uint32_t>(width);
        const auto pixelHeight = static_cast<uint32_t>(height);

        // An alpha below opaque: the canvas shows none, and the capture says what is shown
        const PixelBuffer captured = CaptureFrame(*backend, Color{40, 90, 200, 128}, [] {});
        ExpectFrameOfColour(captured, pixelWidth, pixelHeight, kBackground);
        ExpectFrameOfColour(ReadCanvas(pixelWidth, pixelHeight), pixelWidth, pixelHeight, kBackground);

        // The back buffer has the top of the picture in its row 0, the canvas in its last one
        const Color top{200, 60, 20, 255};
        CaptureFrame(*backend, kBackground, [&] { backend->DrawFilledRect(0.0f, 0.0f, static_cast<float>(pixelWidth), 8.0f, top); });
        const PixelBuffer shown = ReadCanvas(pixelWidth, pixelHeight);
        ExpectPixel(shown, 4, pixelHeight - 4, top);
        ExpectPixel(shown, 4, 4, kBackground);

        ASSERT_TRUE(SDL_SetWindowSize(window.GetSDLWindow(), static_cast<int>(kOtherWidth), static_cast<int>(kOtherHeight)));
        ASSERT_TRUE(SDL_GetWindowSizeInPixels(window.GetSDLWindow(), &width, &height));
        EXPECT_NE(static_cast<uint32_t>(width), pixelWidth);
        ExpectFrameOfColour(CaptureFrame(*backend, kBackground, [] {}), static_cast<uint32_t>(width), static_cast<uint32_t>(height), kBackground);
        EXPECT_EQ(backend->GetOutputWidth(), static_cast<float>(width));

        ExpectNoGlError();
        backend->Destroy();
        window.Destroy();
    }

}  // namespace BECore::Tests
