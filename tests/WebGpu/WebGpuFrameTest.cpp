#include <BECore/RefCounted/New.h>
#include <CoreSDL/SDLMainWindow.h>
#include <SDL3/SDL_video.h>
#include <WebGpu/WebGpuTestSupport.h>
#include <emscripten/em_js.h>
#include <emscripten/emscripten.h>

// A pixel of the canvas as the page would show it: the canvas keeps the picture of a frame until the task that presented it ends, so it
// is read with nothing awaited after Present()
EM_JS(uint32_t, BagiWebGpuReadCanvasPixel, (int x, int y), {
    var canvas = document.querySelector('#canvas');
    var copy = new OffscreenCanvas(canvas.width, canvas.height).getContext('2d');
    copy.drawImage(canvas, 0, 0);
    var pixel = copy.getImageData(x, y, 1, 1).data;
    return (pixel[0] | (pixel[1] << 8) | (pixel[2] << 16) | (pixel[3] << 24)) >>> 0;
});

// The loss is a flag of the page: a device destroyed for real would be the one all cases share
EM_JS(void, BagiWebGpuTestSetLost, (int lost), { Module["bagiWebGpu"]["lost"] = lost ? "lost by a test" : ""; });

// Stands in for the function of web/shell.html, which the test page has not
EM_JS(void, BagiWebGpuTestCountLosses, (), {
    Module["bagiTestLosses"] = 0;
    Module["bagiGraphicsLost"] = function() {
        Module["bagiTestLosses"] += 1;
    };
});

EM_JS(int, BagiWebGpuTestTakeLosses, (), {
    delete Module["bagiGraphicsLost"];
    return Module["bagiTestLosses"];
});

namespace BECore::Tests {

    namespace {

        // The page's device is lost while this lives
        class LostPageDevice {
        public:
            LostPageDevice() {
                BagiWebGpuTestSetLost(1);
            }
            ~LostPageDevice() {
                BagiWebGpuTestSetLost(0);
            }
            LostPageDevice(const LostPageDevice&) = delete;
            LostPageDevice& operator=(const LostPageDevice&) = delete;
        };

        void ExpectRefused(const Optional<CaptureResult>& answer) {
            ASSERT_TRUE(answer);
            EXPECT_FALSE(answer->has_value());
        }

        // Not square, so that a swapped width and height shows, and rows that do not fill the alignment of a read-back
        constexpr uint32_t kWidth = 100;
        constexpr uint32_t kHeight = 48;
        const Color kBackground{40, 90, 200, 255};

        void ExpectFrameOfColour(const PixelBuffer& image, uint32_t width, uint32_t height, const Color& colour) {
            EXPECT_EQ(image.width, width);
            EXPECT_EQ(image.height, height);
            EXPECT_EQ(image.rgba.size(), size_t{width} * height * kPixelChannels);
            ExpectPixel(image, 0, 0, colour);
            ExpectPixel(image, width - 1, 0, colour);
            ExpectPixel(image, 0, height - 1, colour);
            ExpectPixel(image, width - 1, height - 1, colour);
        }

        // The one pixel of the canvas at (@p x, @p y), as a picture of its own
        PixelBuffer ReadCanvasPixel(uint32_t x, uint32_t y) {
            const uint32_t pixel = BagiWebGpuReadCanvasPixel(static_cast<int>(x), static_cast<int>(y));
            return PixelBuffer{1, 1, {static_cast<uint8_t>(pixel), static_cast<uint8_t>(pixel >> 8), static_cast<uint8_t>(pixel >> 16), static_cast<uint8_t>(pixel >> 24)}};
        }

        // Asks for a capture whose answer goes to @p answer
        void AskForCapture(WebGpuRendererBackend& backend, Optional<CaptureResult>& answer) {
            backend.RequestCapture([&answer](CaptureResult result) { answer = std::move(result); });
        }

    }  // namespace

    TEST(WebGpuFrameTest, AnEmptyFrameIsTheColourOfBeginFrameAtTheSizeAskedFor) {
        WithWebGpuBackend(kWidth, kHeight, [](WebGpuRendererBackend& backend) {
            EXPECT_EQ(backend.GetOutputWidth(), static_cast<float>(kWidth));
            EXPECT_EQ(backend.GetOutputHeight(), static_cast<float>(kHeight));
            ExpectFrameOfColour(CaptureFrame(backend, kBackground, [] {}), kWidth, kHeight, kBackground);
        });
    }

    // A colour goes to linear light and the sRGB back buffer encodes it again: dark and middle values show a missing step
    TEST(WebGpuFrameTest, EveryFrameKeepsItsColourThroughTheSrgbBackBuffer) {
        WithWebGpuBackend(kWidth, kHeight, [](WebGpuRendererBackend& backend) {
            for (const Color& colour : {Color{128, 128, 128, 255}, Color{8, 30, 60, 255}, Color{255, 0, 200, 255}}) {
                ExpectFrameOfColour(CaptureFrame(backend, colour, [] {}), kWidth, kHeight, colour);
            }
        });
    }

    TEST(WebGpuFrameTest, TheAnswerOfACaptureComesAfterThePresentThatTookIt) {
        WithWebGpuBackend(kWidth, kHeight, [](WebGpuRendererBackend& backend) {
            Optional<CaptureResult> answer;
            AskForCapture(backend, answer);  // outside a frame: the next one serves it
            backend.BeginFrame(kBackground);
            backend.Present();
            EXPECT_FALSE(answer);
            backend.WaitIdle();
            ASSERT_TRUE(answer);
            ASSERT_TRUE(answer->has_value()) << answer->error().c_str();
            ExpectPixel(**answer, 0, 0, kBackground);
        });
    }

    TEST(WebGpuFrameTest, ACaptureWithoutAStartedBackendAnswersAnError) {
        const IntrusivePtr<WebGpuRendererBackend> fresh = New<WebGpuRendererBackend>();
        Optional<CaptureResult> before;
        AskForCapture(*fresh, before);
        ASSERT_TRUE(before);
        EXPECT_FALSE(before->has_value());
    }

    TEST(WebGpuFrameTest, ANewerCaptureRequestAnswersThePendingOneWithAnError) {
        WithWebGpuBackend(kWidth, kHeight, [](WebGpuRendererBackend& backend) {
            Optional<CaptureResult> replaced;
            AskForCapture(backend, replaced);
            const PixelBuffer image = CaptureFrame(backend, kBackground, [] {});
            ASSERT_TRUE(replaced);
            EXPECT_FALSE(replaced->has_value());
            ExpectPixel(image, 0, 0, kBackground);
        });
    }

    // One request is still waiting for a frame, the other was taken by one and waits for the browser
    TEST(WebGpuFrameTest, DestroyAnswersEveryCaptureWithAnError) {
        WithWebGpuBackend(kWidth, kHeight, [](WebGpuRendererBackend& backend) {
            Optional<CaptureResult> taken;
            AskForCapture(backend, taken);
            backend.BeginFrame(kBackground);
            backend.Present();
            Optional<CaptureResult> waiting;
            AskForCapture(backend, waiting);
            backend.Destroy();
            ASSERT_TRUE(taken);
            EXPECT_FALSE(taken->has_value());
            ASSERT_TRUE(waiting);
            EXPECT_FALSE(waiting->has_value());
            EXPECT_EQ(backend.GetOutputWidth(), 0.0f);
            // The browser answers the dropped read-back while this waits, into nothing
            emscripten_sleep(100);

            ASSERT_TRUE(backend.InitializeOffscreen(kWidth, kHeight));
            ExpectFrameOfColour(CaptureFrame(backend, kBackground, [] {}), kWidth, kHeight, kBackground);
        });
    }

    TEST(WebGpuFrameTest, ABackendDestroyedInTheMiddleOfAFrameStartsAgain) {
        WithWebGpuBackend(kWidth, kHeight, [](WebGpuRendererBackend& backend) {
            const PixelBuffer texels{2, 2, Vector<uint8_t>(size_t{2} * 2 * kPixelChannels, 255)};
            IntrusivePtr<ITexture> texture = backend.CreateTexture(texels.rgba.data(), texels.width, texels.height);
            ASSERT_TRUE(texture);
            backend.BeginFrame(kBackground);
            backend.DrawTexture(*texture, nullptr, 0.0f, 0.0f, static_cast<float>(kWidth), static_cast<float>(kHeight));
            backend.Flush();
            texture = {};  // released while the open encoder names it
            Optional<CaptureResult> pending;
            AskForCapture(backend, pending);
            backend.Destroy();
            ExpectRefused(pending);
            EXPECT_EQ(backend.GetOutputWidth(), 0.0f);

            // Calls a stopped backend takes without a device
            backend.BeginFrame(kBackground);
            backend.Present();
            backend.Destroy();

            const Color colour{200, 60, 20, 255};
            ASSERT_TRUE(backend.InitializeOffscreen(kWidth, kHeight));
            backend.Present();  // no frame is open
            ExpectFrameOfColour(CaptureFrame(backend, colour, [] {}), kWidth, kHeight, colour);
        });
    }

    TEST(WebGpuFrameTest, ALostDeviceEndsTheFramesRefusesTheCapturesAndTellsThePageOnce) {
        EngineEnvironment::EnsureCoreServices();
        const int errorsBefore = GetWebGpuPageErrorCount();
        SDLMainWindow window;
        ASSERT_TRUE(window.Initialize("config/SDLWindowConfig.xml"));
        const IntrusivePtr<WebGpuRendererBackend> backend = New<WebGpuRendererBackend>();
        ASSERT_TRUE(backend->Initialize(window));
        Optional<CaptureResult> taken;
        AskForCapture(*backend, taken);
        backend->BeginFrame(kBackground);
        backend->Present();
        Optional<CaptureResult> waiting;
        AskForCapture(*backend, waiting);
        (void)backend->TakeRenderCounters();
        BagiWebGpuTestCountLosses();
        {
            const LostPageDevice lost;
            for (int frame = 0; frame < 2; ++frame) {
                backend->BeginFrame(kBackground);
                backend->DrawFilledRect(0.0f, 0.0f, static_cast<float>(kWidth), static_cast<float>(kHeight), Color{255, 0, 0, 255});
                backend->Present();
            }
            EXPECT_EQ(backend->TakeRenderCounters().drawCalls, 0u);
            ExpectRefused(taken);
            ExpectRefused(waiting);
            Optional<CaptureResult> later;
            AskForCapture(*backend, later);
            ExpectRefused(later);
            EXPECT_EQ(BagiWebGpuTestTakeLosses(), 1);

            // A start on a lost device fails, so that the fallback renderer gets the page
            const IntrusivePtr<WebGpuRendererBackend> fresh = New<WebGpuRendererBackend>();
            EXPECT_FALSE(fresh->InitializeOffscreen(kWidth, kHeight));
        }
        ExpectNoWebGpuErrorSince(*backend, errorsBefore);
        backend->Destroy();
        ASSERT_TRUE(backend->InitializeOffscreen(kWidth, kHeight));
        ExpectFrameOfColour(CaptureFrame(*backend, kBackground, [] {}), kWidth, kHeight, kBackground);
        backend->Destroy();
    }

    TEST(WebGpuFrameTest, InAWindowTheFrameIsShownInTheCanvasAndTheBackBufferFollowsTheSize) {
        EngineEnvironment::EnsureCoreServices();
        const int errorsBefore = GetWebGpuPageErrorCount();
        SDLMainWindow window;
        ASSERT_TRUE(window.Initialize("config/SDLWindowConfig.xml"));
        const IntrusivePtr<WebGpuRendererBackend> backend = New<WebGpuRendererBackend>();
        ASSERT_TRUE(backend->Initialize(window));
        ASSERT_TRUE(SDL_SetWindowSize(window.GetSDLWindow(), static_cast<int>(kWidth), static_cast<int>(kHeight)));
        int width = 0;
        int height = 0;
        ASSERT_TRUE(SDL_GetWindowSizeInPixels(window.GetSDLWindow(), &width, &height));
        const auto pixelWidth = static_cast<uint32_t>(width);
        const auto pixelHeight = static_cast<uint32_t>(height);

        // An alpha below opaque: the canvas shows none, and the capture says what is shown
        const Color translucent{kBackground.r, kBackground.g, kBackground.b, 128};
        Optional<CaptureResult> captured;
        AskForCapture(*backend, captured);
        backend->BeginFrame(translucent);
        backend->Present();
        ExpectPixel(ReadCanvasPixel(pixelWidth - 1, pixelHeight - 1), 0, 0, kBackground);
        backend->WaitIdle();
        ASSERT_TRUE(captured);
        ASSERT_TRUE(captured->has_value()) << captured->error().c_str();
        ExpectFrameOfColour(**captured, pixelWidth, pixelHeight, kBackground);

        ExpectNoWebGpuErrorSince(*backend, errorsBefore);
        backend->Destroy();
    }

}  // namespace BECore::Tests
