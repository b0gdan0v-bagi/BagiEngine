#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlService.h>
#include <BECore/DecodePng.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/MipChain.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/UI/UICanvasLayout.h>
#include <BECore/UI/UIEnvironment.h>
#include <BECore/Utils/ScopeGuard.h>
#include <Common/ControlTestSupport.h>
#include <Common/DestroyTally.h>
#include <Common/EngineEnvironment.h>
#include <Common/MachineProbes.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <CoreSDL/SDLMainWindow.h>
#include <CoreSDL/SDLRendererBackend.h>
#include <CoreSDL/SDLScreenshot.h>
#include <Events/RenderEvents.h>
#include <SDL3_image/SDL_image.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kWindowConfig = "config/SDLWindowConfig.xml";
        constexpr StringView kPngBase64Prefix = "iVBORw0KGgo";  // the 8 bytes of a PNG signature in base64

        using Pixel = Array<uint8_t, 4>;

        const Color kBackground{10, 20, 30, 255};
        const Color kRed{255, 0, 0, 255};

        /// The rectangle from (x0, y0) to (x1, y1) as two triangles of one color, with the whole texture over it
        struct GeometryQuad {
            Array<GeometryVertex, 4> vertices;
            Array<int, 6> indices = {0, 1, 2, 0, 2, 3};
        };

        GeometryQuad Quad(float x0, float y0, float x1, float y1, Color color) {
            GeometryQuad quad;
            quad.vertices = {{{x0, y0, color, 0.0f, 0.0f}, {x1, y0, color, 1.0f, 0.0f}, {x1, y1, color, 1.0f, 1.0f}, {x0, y1, color, 0.0f, 1.0f}}};
            return quad;
        }

        /// The pixel at (@p x, @p y); a failure of the case and a blank pixel when the image does not hold it (a capture that failed is empty)
        Pixel PixelAt(const PixelBuffer& image, uint32_t x, uint32_t y) {
            const size_t offset = (static_cast<size_t>(y) * image.width + x) * 4;
            if (x >= image.width || y >= image.height || offset + 4 > image.rgba.size()) {
                ADD_FAILURE() << "no pixel (" << x << ", " << y << ") in an image of " << image.width << " x " << image.height << " with " << image.rgba.size() << " bytes";
                return {};
            }
            return {image.rgba[offset], image.rgba[offset + 1], image.rgba[offset + 2], image.rgba[offset + 3]};
        }

        Pixel AsPixel(const Color& color) {
            return {color.r, color.g, color.b, color.a};
        }

        PixelBuffer MakeImage(uint32_t width, uint32_t height, const Color& fill) {
            PixelBuffer image;
            image.width = width;
            image.height = height;
            image.rgba.resize(static_cast<size_t>(width) * height * 4);
            for (size_t i = 0; i < image.rgba.size(); i += 4) {
                image.rgba[i] = fill.r;
                image.rgba[i + 1] = fill.g;
                image.rgba[i + 2] = fill.b;
                image.rgba[i + 3] = fill.a;
            }
            return image;
        }

        constexpr uint32_t kQuadrantTextureSize = 8;  // texels per side of the test texture of MakeQuadrants()
        constexpr uint32_t kQuadrantBlock = kQuadrantTextureSize / 2;
        constexpr size_t kChannelCount = 4;

        /// A texture image of four blocks of 4 by 4 texels, one color each: top-left, top-right, bottom-left, bottom-right. Asymmetric on both axes, so a turn and a flip show.
        PixelBuffer MakeQuadrants(const Array<Color, 4>& colors) {
            PixelBuffer image;
            image.width = kQuadrantTextureSize;
            image.height = kQuadrantTextureSize;
            image.rgba.resize(static_cast<size_t>(kQuadrantTextureSize) * kQuadrantTextureSize * kChannelCount);
            for (uint32_t row = 0; row < kQuadrantTextureSize; ++row) {
                for (uint32_t column = 0; column < kQuadrantTextureSize; ++column) {
                    const Color& color = colors[(row / kQuadrantBlock) * 2 + column / kQuadrantBlock];
                    const size_t offset = (static_cast<size_t>(row) * kQuadrantTextureSize + column) * kChannelCount;
                    image.rgba[offset] = color.r;
                    image.rgba[offset + 1] = color.g;
                    image.rgba[offset + 2] = color.b;
                    image.rgba[offset + 3] = color.a;
                }
            }
            return image;
        }

        // The picture of the cases of the mip chain, and the side it is shrunk to: an eighth, which is level 3
        constexpr uint32_t kLargeSide = 64;
        constexpr uint32_t kLargeLevels = 7;
        constexpr float kShrunkSide = 8.0f;
        constexpr uint32_t kPatternBlock = 8;
        const Color kWhite{255, 255, 255, 255};
        const Color kBlack{0, 0, 0, 255};
        const Pixel kPatternAverage{225, 225, 225, 255};  // three quarters of white in linear light

        PixelBuffer MakeLargeImage(FunctionRef<Color(uint32_t column, uint32_t row)> texel) {
            PixelBuffer image = MakeImage(kLargeSide, kLargeSide, kBlack);
            for (uint32_t row = 0; row < kLargeSide; ++row) {
                for (uint32_t column = 0; column < kLargeSide; ++column) {
                    const Color color = texel(column, row);
                    const size_t offset = (static_cast<size_t>(row) * kLargeSide + column) * 4;
                    image.rgba[offset] = color.r;
                    image.rgba[offset + 1] = color.g;
                    image.rgba[offset + 2] = color.b;
                    image.rgba[offset + 3] = color.a;
                }
            }
            return image;
        }

        /// Blocks of 8 by 8 texels, white with a black middle of 4 by 4: a picture shrunk to an eighth without a chain reads one or the other, not their average
        PixelBuffer MakeBlockPattern() {
            return MakeLargeImage([](uint32_t column, uint32_t row) {
                const uint32_t x = column % kPatternBlock;
                const uint32_t y = row % kPatternBlock;
                return x >= 2 && x < 6 && y >= 2 && y < 6 ? kBlack : kWhite;
            });
        }

        /// Four solid quadrants of 32 by 32 texels: top-left, top-right, bottom-left, bottom-right
        PixelBuffer MakeLargeQuadrants(const Array<Color, 4>& colors) {
            return MakeLargeImage([&colors](uint32_t column, uint32_t row) { return colors[(row / (kLargeSide / 2)) * 2 + column / (kLargeSide / 2)]; });
        }

        /// Appends the rectangle at (x, y) of @p side by @p side with the whole texture over it
        void AppendSquare(Vector<GeometryVertex>& vertices, Vector<int>& indices, float x, float y, float side) {
            const GeometryQuad quad = Quad(x, y, x + side, y + side, kWhite);
            const int first = static_cast<int>(vertices.size());
            vertices.insert(vertices.end(), quad.vertices.begin(), quad.vertices.end());
            for (const int index : quad.indices) {
                indices.push_back(first + index);
            }
        }

        /// The size that the IHDR chunk of a PNG file gives (big-endian, at bytes 16 to 23)
        Pair<uint32_t, uint32_t> PngSize(const Vector<uint8_t>& png) {
            const auto read = [&png](size_t at) {
                return (static_cast<uint32_t>(png[at]) << 24) | (static_cast<uint32_t>(png[at + 1]) << 16) | (static_cast<uint32_t>(png[at + 2]) << 8) | png[at + 3];
            };
            return {read(16), read(20)};
        }

        /// A renderer that draws nothing and keeps the default captures, like a backend that cannot read its output back
        class BlindRenderer : public RecordingRenderer {
        public:
            BlindRenderer() {
                width = 0.0f;
                height = 0.0f;
            }
        };

        /// True when every channel is within @p tolerance (a software blend rounds differently from the exact value)
        bool IsNear(const Pixel& actual, const Pixel& expected, int tolerance) {
            for (size_t i = 0; i < actual.size(); ++i) {
                if (std::abs(static_cast<int>(actual[i]) - static_cast<int>(expected[i])) > tolerance) {
                    return false;
                }
            }
            return true;
        }

        constexpr int kBlendTolerance = 4;

        /// A headless window with the SDL renderer on it. A machine without the dummy video driver skips the test.
        class SDLCaptureTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                if (!HasDummyVideoDriver()) {
                    GTEST_SKIP() << kNoDummyVideoDriverSkip;
                }
                if (!HasSoftwareRenderDriver()) {
                    GTEST_SKIP() << kNoSoftwareRenderDriverSkip;
                }
                window = New<SDLMainWindow>();
                window->SetHeadless(true);
                if (!window->Initialize(kWindowConfig)) {
                    window.Reset();
                    FAIL() << "no headless window: " << SDL_GetError();
                }
                renderer = New<SDLRendererBackend>();
                if (!renderer->Initialize(*window)) {
                    renderer.Reset();
                    FAIL() << "no software renderer: " << SDL_GetError();
                }
            }

            void TearDown() override {
                if (renderer) {
                    renderer->Destroy();
                }
                if (window) {
                    window->Destroy();
                }
            }

            /// Draws the background and a red rectangle at (100, 50) of 200 by 100
            void DrawFrame() {
                renderer->Clear(kBackground);
                renderer->DrawFilledRect(100.0f, 50.0f, 200.0f, 100.0f, kRed);
            }

            /// Presents the frame and returns what was on the back buffer
            PixelBuffer PresentAndRead() {
                Optional<CaptureResult> captured;
                renderer->RequestCapture([&captured](CaptureResult result) { captured = std::move(result); });
                renderer->Present();
                if (!captured || !captured->has_value()) {
                    ADD_FAILURE() << "the frame was not captured";
                    return {};
                }
                return std::move(**captured);
            }

            /// A texture of one color, made through the renderer
            IntrusivePtr<ITexture> MakeSolidTexture(uint32_t width, uint32_t height, const Color& color) {
                const PixelBuffer image = MakeImage(width, height, color);
                return renderer->CreateTexture(image.rgba.data(), width, height);
            }

            IntrusivePtr<ITexture> MakeTexture(const PixelBuffer& image, TextureMips mips = TextureMips::Full()) {
                return renderer->CreateTexture(image.rgba.data(), image.width, image.height, mips);
            }

            /// The square of side kShrunkSide at (@p x, @p y) shows the average of the block pattern
            static void ExpectPatternAverage(const PixelBuffer& image, uint32_t x, uint32_t y) {
                for (const auto& [dx, dy] : {Pair<uint32_t, uint32_t>{1, 1}, {4, 4}, {6, 2}}) {
                    const Pixel actual = PixelAt(image, x + dx, y + dy);
                    EXPECT_TRUE(IsNear(actual, kPatternAverage, kBlendTolerance)) << "at (" << x + dx << ", " << y + dy << "): " << static_cast<int>(actual[0]);
                }
            }

            IntrusivePtr<SDLMainWindow> window;
            IntrusivePtr<SDLRendererBackend> renderer;
        };

        /// A ControlService of its own with the `screenshot` method, answering from the window and renderer of SDLCaptureTest
        class ScreenshotControlTest : public SDLCaptureTest {
        protected:
            void SetUp() override {
                SDLCaptureTest::SetUp();
                if (IsSkipped()) {
                    return;
                }
                previousRenderer = CoreManager::GetRenderer();
                CoreManager::GetRendererManager().SetRenderer(renderer);
                RegisterScreenshotControl(service);
            }

            void TearDown() override {
                CoreManager::GetRendererManager().SetRenderer(previousRenderer);
                SDLCaptureTest::TearDown();
            }

            void Post(const char* method, StringView paramsText = {}) {
                service.Post(MakeRequestText(++lastId, method, paramsText), [this](String text) {
                    lastText = text;
                    responses.emplace_back(StringView(text.c_str(), text.size()));
                });
            }

            JsonView Result(size_t index) const {
                return index < responses.size() ? responses[index].Result() : JsonView();
            }

            ControlService service;
            Vector<ControlReply> responses;
            String lastText;  // the text of the newest response, as the transport got it
            IntrusivePtr<IRenderer> previousRenderer;
            int64_t lastId = 0;
        };

        /// Draws a scene unbatched and batched on the same renderer, to compare the two images
        class SDLBatchCaptureTest : public SDLCaptureTest {
        protected:
            PixelBuffer Render(bool batched, FunctionRef<void()> scene) {
                renderer->SetBatchingEnabled(batched);
                renderer->Clear(kBackground);
                scene();
                return PresentAndRead();
            }

            /// How many pixels differ between the unbatched and the batched image of @p scene
            size_t DifferingPixels(FunctionRef<void()> scene) {
                const PixelBuffer plain = Render(false, scene);
                const PixelBuffer batched = Render(true, scene);
                if (plain.rgba.empty() || plain.rgba.size() != batched.rgba.size()) {
                    ADD_FAILURE() << "a frame was not captured";
                    return plain.rgba.size() + batched.rgba.size();
                }
                size_t differing = 0;
                for (size_t i = 0; i < plain.rgba.size(); i += kChannelCount) {
                    if (!std::equal(plain.rgba.begin() + static_cast<ptrdiff_t>(i), plain.rgba.begin() + static_cast<ptrdiff_t>(i + kChannelCount), batched.rgba.begin() + static_cast<ptrdiff_t>(i))) {
                        ++differing;
                    }
                }
                return differing;
            }
        };

    }  // namespace

    TEST_F(SDLCaptureTest, TheWindowIsHeadlessAndHasNoGpuSurface) {
        EXPECT_TRUE(window->IsHeadless());
        EXPECT_EQ(String(SDL_GetCurrentVideoDriver()), "dummy");
        EXPECT_GT(renderer->GetOutputWidth(), 0.0f);
        EXPECT_GT(renderer->GetOutputHeight(), 0.0f);
    }

    TEST_F(SDLCaptureTest, AHeadlessRendererDoesNotWaitForADisplay) {
        int interval = -1;
        ASSERT_TRUE(SDL_GetRenderVSync(renderer->GetSDLRenderer(), &interval)) << SDL_GetError();
        EXPECT_EQ(interval, 0);
    }

    TEST_F(SDLCaptureTest, CaptureReadsWhatWasDrawn) {
        Optional<CaptureResult> captured;
        DrawFrame();
        renderer->RequestCapture([&captured](CaptureResult result) { captured = std::move(result); });
        renderer->Present();

        ASSERT_TRUE(captured.has_value());
        ASSERT_TRUE(captured->has_value()) << captured->error().c_str();
        const PixelBuffer& image = **captured;
        EXPECT_EQ(static_cast<float>(image.width), renderer->GetOutputWidth());
        EXPECT_EQ(static_cast<float>(image.height), renderer->GetOutputHeight());
        ASSERT_EQ(image.rgba.size(), static_cast<size_t>(image.width) * image.height * 4);
        EXPECT_EQ(PixelAt(image, 150, 80), AsPixel(kRed));
        EXPECT_EQ(PixelAt(image, 5, 5), AsPixel(kBackground));
        EXPECT_EQ(PixelAt(image, 400, 300), AsPixel(kBackground));
    }

    TEST_F(SDLCaptureTest, TheRendererAndTheCaptureFollowASimulatedSize) {
        ASSERT_TRUE(window->Simulate(WindowSimulation{.width = 480, .height = 480}));

        EXPECT_EQ(renderer->GetOutputWidth(), 480.0f);
        EXPECT_EQ(renderer->GetOutputHeight(), 480.0f);
        DrawFrame();
        const PixelBuffer image = PresentAndRead();
        ASSERT_EQ(image.width, 480u);
        ASSERT_EQ(image.height, 480u);
        EXPECT_EQ(PixelAt(image, 150, 80), AsPixel(kRed));
        EXPECT_EQ(PixelAt(image, 300, 80), AsPixel(kBackground));
        EXPECT_EQ(PixelAt(image, 479, 479), AsPixel(kBackground));
    }

    TEST_F(SDLCaptureTest, TheOutputIsInPixelsWhenTheSimulatedDensityIsTwo) {
        ASSERT_TRUE(window->Simulate(WindowSimulation{.width = 300, .height = 200, .density = 2.0f}));

        EXPECT_EQ(renderer->GetOutputWidth(), 600.0f);
        EXPECT_EQ(renderer->GetOutputHeight(), 400.0f);
        renderer->Clear(kBackground);
        renderer->DrawFilledRect(500.0f, 300.0f, 100.0f, 100.0f, kRed);  // the bottom right corner of the output
        const PixelBuffer image = PresentAndRead();
        ASSERT_EQ(image.width, 600u);
        ASSERT_EQ(image.height, 400u);
        EXPECT_EQ(PixelAt(image, 599, 399), AsPixel(kRed));
        EXPECT_EQ(PixelAt(image, 500, 300), AsPixel(kRed));
        EXPECT_EQ(PixelAt(image, 499, 299), AsPixel(kBackground));
    }

    TEST_F(SDLCaptureTest, TheRendererFollowsEveryResizeInARow) {
        for (const auto& [width, height] : {Pair<int, int>{480, 480}, {64, 4096}, {1000, 120}, {300, 200}}) {
            ASSERT_TRUE(window->Simulate(WindowSimulation{.width = width, .height = height}));
            EXPECT_EQ(renderer->GetOutputWidth(), static_cast<float>(width));
            EXPECT_EQ(renderer->GetOutputHeight(), static_cast<float>(height));
        }
    }

    TEST_F(SDLCaptureTest, AScreenCanvasLaysOutForTheSimulatedWindow) {
        const WindowInsets notch{.top = 40.0f};
        ASSERT_TRUE(window->Simulate(WindowSimulation{.width = 300, .height = 200, .density = 2.0f, .safeArea = notch}));

        UICanvasLayout layout;
        layout.params.space = CanvasSpace::Screen;
        layout.params.scaleMode = CanvasScaleMode::ConstantPixelSize;
        layout.params.useSafeArea = true;
        layout.Update(CoreManager::GetUIEnvironment().MakeContext(window.Get(), renderer->GetOutputWidth(), renderer->GetOutputHeight()));

        const UICanvasResolved& resolved = layout.GetResolved();
        EXPECT_FLOAT_EQ(resolved.scale, 2.0f);
        EXPECT_FLOAT_EQ(resolved.bounds.w, 300.0f);
        EXPECT_FLOAT_EQ(resolved.bounds.h, 200.0f);
        EXPECT_FLOAT_EQ(resolved.safeBounds.y, 40.0f);
        EXPECT_FLOAT_EQ(resolved.safeBounds.h, 160.0f);

        ASSERT_TRUE(window->Simulate(WindowSimulation{.width = 480, .height = 480}));
        layout.Update(CoreManager::GetUIEnvironment().MakeContext(window.Get(), renderer->GetOutputWidth(), renderer->GetOutputHeight()));
        EXPECT_FLOAT_EQ(layout.GetResolved().scale, 1.0f);
        EXPECT_FLOAT_EQ(layout.GetResolved().bounds.w, 480.0f);
        EXPECT_FLOAT_EQ(layout.GetResolved().safeBounds.y, 0.0f);
    }

    TEST_F(SDLCaptureTest, CaptureIsServedAtThePresentAndOnlyOnce) {
        int calls = 0;
        DrawFrame();
        renderer->RequestCapture([&calls](CaptureResult) { ++calls; });
        EXPECT_EQ(calls, 0);  // not before the frame is presented

        renderer->Present();
        EXPECT_EQ(calls, 1);
        DrawFrame();
        renderer->Present();
        EXPECT_EQ(calls, 1);
    }

    TEST_F(SDLCaptureTest, NewerRequestReplacesTheOlderOne) {
        Optional<CaptureResult> first;
        Optional<CaptureResult> second;
        DrawFrame();
        renderer->RequestCapture([&first](CaptureResult result) { first = std::move(result); });
        renderer->RequestCapture([&second](CaptureResult result) { second = std::move(result); });

        ASSERT_TRUE(first.has_value());  // answered at once, with an error
        EXPECT_FALSE(first->has_value());
        EXPECT_FALSE(second.has_value());
        renderer->Present();
        ASSERT_TRUE(second.has_value());
        EXPECT_TRUE(second->has_value());
    }

    TEST_F(SDLCaptureTest, AMoveOnlyCaptureIsAnsweredOnceAndDestroyedOnce) {
        int destroyed = 0;
        int calls = 0;
        DrawFrame();
        renderer->RequestCapture([token = DestroyTally(destroyed), &calls](CaptureResult) { ++calls; });
        EXPECT_EQ(destroyed, 0);

        renderer->Present();
        EXPECT_EQ(calls, 1);
        EXPECT_EQ(destroyed, 1);
    }

    TEST_F(SDLCaptureTest, AReplacedMoveOnlyCaptureIsAnsweredAndDestroyedOnce) {
        int destroyed = 0;
        int calls = 0;
        DrawFrame();
        renderer->RequestCapture([token = DestroyTally(destroyed), &calls](CaptureResult) { ++calls; });
        renderer->RequestCapture([](CaptureResult) {});

        EXPECT_EQ(calls, 1);
        EXPECT_EQ(destroyed, 1);
    }

    TEST_F(SDLCaptureTest, CaptureStillWorksWhenThePresentComesFromTheRenderEvent) {
        Optional<CaptureResult> captured;
        DrawFrame();
        renderer->RequestCapture([&captured](CaptureResult result) { captured = std::move(result); });
        RenderEvents::RenderPresentEvent::Emit();

        ASSERT_TRUE(captured.has_value());
        EXPECT_TRUE(captured->has_value());
    }

    TEST_F(SDLCaptureTest, DestroyDropsAPendingRequest) {
        int calls = 0;
        renderer->RequestCapture([&calls](CaptureResult) { ++calls; });

        renderer->Destroy();

        EXPECT_EQ(calls, 0);
    }

    TEST_F(SDLCaptureTest, ATranslucentRectBlendsWithWhatIsBehindIt) {
        renderer->Clear(kBackground);
        renderer->DrawFilledRect(100.0f, 50.0f, 200.0f, 100.0f, Color{255, 0, 0, 128});

        const PixelBuffer image = PresentAndRead();

        // 128 / 255 of red over (10, 20, 30)
        EXPECT_TRUE(IsNear(PixelAt(image, 150, 80), {133, 10, 15, 255}, kBlendTolerance));
        EXPECT_EQ(PixelAt(image, 5, 5), AsPixel(kBackground));
    }

    TEST_F(SDLCaptureTest, CreateTextureMakesATextureOfTheGivenSize) {
        auto texture = MakeSolidTexture(8, 4, kRed);

        ASSERT_TRUE(texture);
        EXPECT_FLOAT_EQ(texture->GetWidth(), 8.0f);
        EXPECT_FLOAT_EQ(texture->GetHeight(), 4.0f);
        EXPECT_EQ(texture->GetState(), ResourceState::Loaded);
        EXPECT_NE(texture->GetNativeHandle(), nullptr);
    }

    TEST_F(SDLCaptureTest, CreateTextureRefusesAnEmptyImage) {
        const uint8_t pixel[4] = {};

        EXPECT_FALSE(renderer->CreateTexture(pixel, 0, 1));
        EXPECT_FALSE(renderer->CreateTexture(pixel, 1, 0));
        EXPECT_FALSE(renderer->CreateTexture(nullptr, 1, 1));
    }

    TEST_F(SDLCaptureTest, ATextureFromPixelsDrawsItsColors) {
        auto texture = MakeSolidTexture(4, 4, Color{0, 255, 0, 255});
        ASSERT_TRUE(texture);

        renderer->Clear(kBackground);
        renderer->DrawTexture(*texture, nullptr, 100.0f, 50.0f, 40.0f, 40.0f);
        const PixelBuffer image = PresentAndRead();

        EXPECT_EQ(PixelAt(image, 120, 70), AsPixel(Color{0, 255, 0, 255}));
        EXPECT_EQ(PixelAt(image, 90, 70), AsPixel(kBackground));
    }

    TEST_F(SDLCaptureTest, TheTintMultipliesTheTexelAndDoesNotStick) {
        auto texture = MakeSolidTexture(4, 4, Color{255, 255, 255, 255});
        ASSERT_TRUE(texture);

        renderer->Clear(kBackground);
        renderer->DrawTexture(*texture, nullptr, 0.0f, 0.0f, 40.0f, 40.0f, Color{255, 0, 0, 255});
        renderer->DrawTexture(*texture, nullptr, 100.0f, 0.0f, 40.0f, 40.0f);  // the same texture, untinted
        const PixelBuffer image = PresentAndRead();

        EXPECT_EQ(PixelAt(image, 20, 20), AsPixel(kRed));
        EXPECT_EQ(PixelAt(image, 120, 20), AsPixel(Color{255, 255, 255, 255}));
    }

    TEST_F(SDLCaptureTest, TheTintAlphaFadesTheTexture) {
        auto texture = MakeSolidTexture(4, 4, Color{255, 255, 255, 255});
        ASSERT_TRUE(texture);

        renderer->Clear(kBackground);
        renderer->DrawTexture(*texture, nullptr, 0.0f, 0.0f, 40.0f, 40.0f, Color{255, 255, 255, 128});
        const PixelBuffer image = PresentAndRead();

        // 128 / 255 of white over (10, 20, 30)
        EXPECT_TRUE(IsNear(PixelAt(image, 20, 20), {132, 137, 142, 255}, kBlendTolerance));
    }

    TEST_F(SDLCaptureTest, HalfOpacityFadesARectOverBlack) {
        renderer->Clear(Color{0, 0, 0, 255});
        {
            ScopedOpacity half(*renderer, 0.5f);
            renderer->DrawFilledRect(100.0f, 50.0f, 200.0f, 100.0f, Color{255, 255, 255, 255});
        }
        renderer->DrawFilledRect(0.0f, 0.0f, 40.0f, 40.0f, Color{255, 255, 255, 255});  // the opacity is back to 1
        const PixelBuffer image = PresentAndRead();

        EXPECT_TRUE(IsNear(PixelAt(image, 150, 80), {128, 128, 128, 255}, kBlendTolerance));
        EXPECT_EQ(PixelAt(image, 20, 20), AsPixel(Color{255, 255, 255, 255}));
    }

    TEST_F(SDLCaptureTest, HalfOpacityFadesATextureOverBlackAndDoesNotStick) {
        auto texture = MakeSolidTexture(4, 4, Color{255, 255, 255, 255});
        ASSERT_TRUE(texture);

        renderer->Clear(Color{0, 0, 0, 255});
        renderer->SetOpacity(0.5f);
        renderer->DrawTexture(*texture, nullptr, 0.0f, 0.0f, 40.0f, 40.0f);
        renderer->DrawTransformedTexture(*texture, nullptr, 100.0f, 0.0f, 40.0f, 40.0f, Color{255, 255, 255, 255}, DrawTransform{45.0f, 120.0f, 20.0f});
        renderer->SetOpacity(1.0f);
        renderer->DrawTexture(*texture, nullptr, 200.0f, 0.0f, 40.0f, 40.0f);  // the same texture at full opacity
        const PixelBuffer image = PresentAndRead();

        EXPECT_TRUE(IsNear(PixelAt(image, 20, 20), {128, 128, 128, 255}, kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 120, 20), {128, 128, 128, 255}, kBlendTolerance));  // the turned branch is faded once
        EXPECT_EQ(PixelAt(image, 220, 20), AsPixel(Color{255, 255, 255, 255}));
    }

    TEST_F(SDLCaptureTest, HalfOpacityFadesGeometryOverBlack) {
        const Color white{255, 255, 255, 255};
        const GeometryQuad quad = Quad(0.0f, 0.0f, 100.0f, 100.0f, white);
        renderer->Clear(Color{0, 0, 0, 255});

        renderer->SetOpacity(0.5f);
        renderer->DrawGeometry(nullptr, quad.vertices, quad.indices, 0.0f, 0.0f);
        renderer->SetOpacity(1.0f);
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        EXPECT_TRUE(IsNear(PixelAt(image, 50, 50), {128, 128, 128, 255}, kBlendTolerance));
    }

    TEST_F(SDLCaptureTest, UntexturedGeometryFillsItsTrianglesWithTheVertexColors) {
        const GeometryQuad quad = Quad(100.0f, 50.0f, 200.0f, 150.0f, kRed);
        renderer->Clear(kBackground);

        renderer->DrawGeometry(nullptr, quad.vertices, quad.indices, 20.0f, 10.0f);
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        EXPECT_EQ(PixelAt(image, 170, 100), AsPixel(kRed));         // inside the quad, which the translation moved to (120, 60) to (220, 160)
        EXPECT_EQ(PixelAt(image, 110, 100), AsPixel(kBackground));  // where it was before the translation
        EXPECT_EQ(PixelAt(image, 170, 40), AsPixel(kBackground));
    }

    TEST_F(SDLCaptureTest, GeometryBlendsByTheAlphaOfItsVertices) {
        const Color half{255, 0, 0, 128};
        const GeometryQuad quad = Quad(0.0f, 0.0f, 100.0f, 100.0f, half);
        renderer->Clear(kBackground);

        renderer->DrawGeometry(nullptr, quad.vertices, quad.indices, 0.0f, 0.0f);
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        // 128/255 of red over (10, 20, 30)
        EXPECT_TRUE(IsNear(PixelAt(image, 50, 50), {132, 10, 15, 255}, kBlendTolerance));
    }

    TEST_F(SDLCaptureTest, GeometryWithATextureMultipliesTheTexelByTheVertexColor) {
        auto texture = MakeSolidTexture(4, 4, Color{255, 255, 255, 255});
        ASSERT_TRUE(texture);
        const Color green{0, 255, 0, 255};
        const GeometryQuad quad = Quad(0.0f, 0.0f, 100.0f, 100.0f, green);
        renderer->Clear(kBackground);

        renderer->DrawGeometry(texture.Get(), quad.vertices, quad.indices, 0.0f, 0.0f);
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        EXPECT_TRUE(IsNear(PixelAt(image, 50, 50), {0, 255, 0, 255}, kBlendTolerance));
    }

    TEST_F(SDLCaptureTest, GeometryIsClippedLikeARect) {
        const GeometryQuad quad = Quad(0.0f, 0.0f, 200.0f, 200.0f, kRed);
        renderer->Clear(kBackground);

        renderer->PushClipRect({50.0f, 50.0f, 40.0f, 40.0f});
        renderer->DrawGeometry(nullptr, quad.vertices, quad.indices, 0.0f, 0.0f);
        renderer->PopClipRect();
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        EXPECT_EQ(PixelAt(image, 60, 60), AsPixel(kRed));
        EXPECT_EQ(PixelAt(image, 120, 120), AsPixel(kBackground));
        EXPECT_EQ(PixelAt(image, 20, 20), AsPixel(kBackground));
    }

    TEST_F(SDLCaptureTest, GeometryWithAnIndexOutOfRangeDrawsNothing) {
        const Vector<GeometryVertex> triangle = {
            {0.0f, 0.0f, kRed, 0.0f, 0.0f},
            {200.0f, 0.0f, kRed, 1.0f, 0.0f},
            {0.0f, 200.0f, kRed, 0.0f, 1.0f},
        };
        const Vector<int> indices = {0, 1, 7};
        renderer->Clear(kBackground);

        renderer->DrawGeometry(nullptr, {triangle.data(), triangle.size()}, {indices.data(), indices.size()}, 0.0f, 0.0f);
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        EXPECT_EQ(PixelAt(image, 20, 20), AsPixel(kBackground));
    }

    TEST_F(SDLCaptureTest, AnAddRectBrightensTheBackgroundAndSaturates) {
        renderer->Clear(kBackground);
        renderer->SetBlendMode(BlendMode::Add);
        renderer->DrawFilledRect(0.0f, 0.0f, 40.0f, 40.0f, Color{250, 100, 0, 255});
        renderer->DrawFilledRect(100.0f, 0.0f, 40.0f, 40.0f, Color{250, 100, 0, 128});  // half of the color is added
        renderer->SetBlendMode(BlendMode::Alpha);
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        EXPECT_TRUE(IsNear(PixelAt(image, 20, 20), {255, 120, 30, 255}, kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 120, 20), {135, 70, 30, 255}, kBlendTolerance));
        EXPECT_EQ(PixelAt(image, 60, 20), AsPixel(kBackground));
    }

    TEST_F(SDLCaptureTest, AMultiplyRectMultipliesTheBackground) {
        renderer->Clear(kBackground);
        renderer->SetBlendMode(BlendMode::Multiply);
        renderer->DrawFilledRect(0.0f, 0.0f, 40.0f, 40.0f, Color{128, 255, 0, 255});
        renderer->DrawFilledRect(100.0f, 0.0f, 40.0f, 40.0f, Color{255, 255, 255, 255});  // white leaves the target as it is
        renderer->DrawFilledRect(200.0f, 0.0f, 40.0f, 40.0f, Color{0, 0, 0, 0});          // alpha 0 leaves it alone as well
        renderer->SetBlendMode(BlendMode::Alpha);
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        EXPECT_TRUE(IsNear(PixelAt(image, 20, 20), {5, 20, 0, 255}, kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 120, 20), AsPixel(kBackground), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 220, 20), AsPixel(kBackground), kBlendTolerance));
    }

    TEST_F(SDLCaptureTest, AnAddTextureBrightensTheBackground) {
        auto texture = MakeSolidTexture(4, 4, Color{100, 50, 200, 255});
        ASSERT_TRUE(texture);

        renderer->Clear(kBackground);
        renderer->SetBlendMode(BlendMode::Add);
        renderer->DrawTexture(*texture, nullptr, 0.0f, 0.0f, 40.0f, 40.0f);
        renderer->SetBlendMode(BlendMode::Alpha);
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        EXPECT_TRUE(IsNear(PixelAt(image, 20, 20), {110, 70, 230, 255}, kBlendTolerance));
    }

    TEST_F(SDLCaptureTest, AMultiplyTextureMultipliesTheBackground) {
        auto texture = MakeSolidTexture(4, 4, Color{128, 255, 0, 255});
        ASSERT_TRUE(texture);

        renderer->Clear(kBackground);
        renderer->SetBlendMode(BlendMode::Multiply);
        renderer->DrawTexture(*texture, nullptr, 0.0f, 0.0f, 40.0f, 40.0f);
        renderer->SetBlendMode(BlendMode::Alpha);
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        EXPECT_TRUE(IsNear(PixelAt(image, 20, 20), {5, 20, 0, 255}, kBlendTolerance));
    }

    TEST_F(SDLCaptureTest, ATextureDoesNotKeepTheBlendModeOfAnEarlierDraw) {
        auto texture = MakeSolidTexture(4, 4, Color{100, 50, 200, 255});
        ASSERT_TRUE(texture);

        renderer->Clear(kBackground);
        renderer->SetBlendMode(BlendMode::Add);
        renderer->DrawTexture(*texture, nullptr, 0.0f, 0.0f, 40.0f, 40.0f);
        renderer->SetBlendMode(BlendMode::Alpha);
        renderer->DrawTexture(*texture, nullptr, 100.0f, 0.0f, 40.0f, 40.0f);  // the same texture, plain alpha again
        renderer->DrawTexture(*texture, nullptr, 200.0f, 0.0f, 40.0f, 40.0f, Color{255, 255, 255, 128});
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        EXPECT_TRUE(IsNear(PixelAt(image, 20, 20), {110, 70, 230, 255}, kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 120, 20), {100, 50, 200, 255}, kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 220, 20), {55, 35, 115, 255}, kBlendTolerance));  // 128 / 255 of the texel over (10, 20, 30)
    }

    TEST_F(SDLCaptureTest, AnAddGeometryBrightensTheBackground) {
        const Color color{250, 100, 0, 255};
        const GeometryQuad quad = Quad(0.0f, 0.0f, 40.0f, 40.0f, color);
        renderer->Clear(kBackground);

        renderer->SetBlendMode(BlendMode::Add);
        renderer->DrawGeometry(nullptr, quad.vertices, quad.indices, 0.0f, 0.0f);
        renderer->SetBlendMode(BlendMode::Alpha);
        renderer->DrawGeometry(nullptr, quad.vertices, quad.indices, 100.0f, 0.0f);  // after the add draw: opaque
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        EXPECT_TRUE(IsNear(PixelAt(image, 20, 20), {255, 120, 30, 255}, kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 120, 20), {250, 100, 0, 255}, kBlendTolerance));
    }

    TEST_F(SDLCaptureTest, AnAddTexturedGeometryBrightensTheBackground) {
        auto texture = MakeSolidTexture(4, 4, Color{100, 50, 200, 255});
        ASSERT_TRUE(texture);
        const Color white{255, 255, 255, 255};
        const GeometryQuad quad = Quad(0.0f, 0.0f, 40.0f, 40.0f, white);
        renderer->Clear(kBackground);

        renderer->SetBlendMode(BlendMode::Add);
        renderer->DrawGeometry(texture.Get(), quad.vertices, quad.indices, 0.0f, 0.0f);
        renderer->SetBlendMode(BlendMode::Alpha);
        renderer->DrawGeometry(texture.Get(), quad.vertices, quad.indices, 100.0f, 0.0f);
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        EXPECT_TRUE(IsNear(PixelAt(image, 20, 20), {110, 70, 230, 255}, kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 120, 20), {100, 50, 200, 255}, kBlendTolerance));
    }

    TEST_F(SDLCaptureTest, ATextureTakesTheBlendModeAndTheTintOfEachDrawWhateverKindMadeTheLastOne) {
        auto texture = MakeSolidTexture(4, 4, Color{100, 50, 200, 255});
        ASSERT_TRUE(texture);
        const Color white{255, 255, 255, 255};
        const GeometryQuad quad = Quad(0.0f, 0.0f, 40.0f, 40.0f, white);
        renderer->Clear(kBackground);

        renderer->SetBlendMode(BlendMode::Add);
        renderer->DrawTexture(*texture, nullptr, 0.0f, 0.0f, 40.0f, 40.0f);
        renderer->SetBlendMode(BlendMode::Alpha);
        renderer->DrawGeometry(texture.Get(), quad.vertices, quad.indices, 100.0f, 0.0f);
        renderer->SetBlendMode(BlendMode::Add);
        renderer->DrawGeometry(texture.Get(), quad.vertices, quad.indices, 200.0f, 0.0f);
        renderer->SetBlendMode(BlendMode::Alpha);
        renderer->DrawTexture(*texture, nullptr, 300.0f, 0.0f, 40.0f, 40.0f);
        renderer->DrawTexture(*texture, nullptr, 400.0f, 0.0f, 40.0f, 40.0f, Color{255, 0, 0, 255});
        renderer->DrawGeometry(texture.Get(), quad.vertices, quad.indices, 500.0f, 0.0f);  // the modulation of the texture is not the geometry's
        renderer->DrawTexture(*texture, nullptr, 600.0f, 0.0f, 40.0f, 40.0f);
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        EXPECT_TRUE(IsNear(PixelAt(image, 20, 20), {110, 70, 230, 255}, kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 120, 20), {100, 50, 200, 255}, kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 220, 20), {110, 70, 230, 255}, kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 320, 20), {100, 50, 200, 255}, kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 420, 20), {100, 0, 0, 255}, kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 520, 20), {100, 50, 200, 255}, kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 620, 20), {100, 50, 200, 255}, kBlendTolerance));
    }

    TEST_F(SDLCaptureTest, ATextureIsLeftOnAlphaForWhoeverDrawsItNext) {
        auto texture = MakeSolidTexture(4, 4, Color{100, 50, 200, 255});
        ASSERT_TRUE(texture);
        const GeometryQuad quad = Quad(0.0f, 0.0f, 40.0f, 40.0f, Color{255, 255, 255, 255});
        // ImGui draws the native handle with the blend mode it carries
        const auto blendOfHandle = [&texture] {
            SDL_BlendMode mode = SDL_BLENDMODE_INVALID;
            SDL_GetTextureBlendMode(static_cast<SDL_Texture*>(texture->GetNativeHandle()), &mode);
            return mode;
        };
        renderer->Clear(kBackground);

        renderer->SetBlendMode(BlendMode::Add);
        renderer->DrawTexture(*texture, nullptr, 0.0f, 0.0f, 40.0f, 40.0f);
        renderer->Flush();
        EXPECT_EQ(blendOfHandle(), SDL_BLENDMODE_BLEND);
        renderer->SetBlendMode(BlendMode::Multiply);
        renderer->DrawGeometry(texture.Get(), quad.vertices, quad.indices, 100.0f, 0.0f);
        renderer->Flush();
        EXPECT_EQ(blendOfHandle(), SDL_BLENDMODE_BLEND);
        renderer->SetBlendMode(BlendMode::Alpha);
    }

    TEST_F(SDLCaptureTest, ARectTurnedBy90DegreesCoversTheTurnedArea) {
        // 100 by 50 at (100, 50), turned about its center (150, 75): it becomes 50 wide and 100 high, x 125 to 175, y 25 to 125
        renderer->Clear(kBackground);
        renderer->DrawTransformedRect(100.0f, 50.0f, 100.0f, 50.0f, kRed, DrawTransform{90.0f, 150.0f, 75.0f});
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        EXPECT_EQ(PixelAt(image, 150, 35), AsPixel(kRed));         // above the old rect, inside the turned one
        EXPECT_EQ(PixelAt(image, 150, 115), AsPixel(kRed));        // below it
        EXPECT_EQ(PixelAt(image, 150, 75), AsPixel(kRed));         // the middle
        EXPECT_EQ(PixelAt(image, 105, 55), AsPixel(kBackground));  // the old corner
        EXPECT_EQ(PixelAt(image, 195, 95), AsPixel(kBackground));  // the opposite old corner
    }

    TEST_F(SDLCaptureTest, ARotatedRectBlendsByTheBlendMode) {
        renderer->Clear(kBackground);
        renderer->SetBlendMode(BlendMode::Add);
        renderer->DrawTransformedRect(100.0f, 50.0f, 100.0f, 50.0f, Color{250, 100, 0, 255}, DrawTransform{90.0f, 150.0f, 75.0f});
        renderer->SetBlendMode(BlendMode::Alpha);
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        EXPECT_TRUE(IsNear(PixelAt(image, 150, 35), {255, 120, 30, 255}, kBlendTolerance));
    }

    TEST_F(SDLCaptureTest, AFlippedTextureShowsTheMirroredColors) {
        // Four blocks of 4 by 4 texels: red, green on the top; blue, white below. Each draw is 40 by 40, so a block is 20 by 20 and its middle is 10 from the edges.
        // The samples lie well inside the blocks. On the software triangle path (DrawGeometry) the UVs 0 to 1 are spread over the texels 0 to n-1 and rounded down
        // (SDL_triangle.c), so a block edge moves and a 2 by 2 texture shows one texel; a transformed texture goes through SDL_RenderTextureRotated and has no such shift.
        const Color white{255, 255, 255, 255};
        const Array<Color, 4> texels = {kRed, Color{0, 255, 0, 255}, Color{0, 0, 255, 255}, white};
        auto texture = MakeTexture(MakeQuadrants(texels));
        ASSERT_TRUE(texture);

        renderer->Clear(kBackground);
        renderer->DrawTransformedTexture(*texture, nullptr, 0.0f, 0.0f, 40.0f, 40.0f, white, DrawTransform{0.0f, 0.0f, 0.0f, true, false});
        renderer->DrawTransformedTexture(*texture, nullptr, 100.0f, 0.0f, 40.0f, 40.0f, white, DrawTransform{0.0f, 0.0f, 0.0f, false, true});
        renderer->DrawTransformedTexture(*texture, nullptr, 200.0f, 0.0f, 40.0f, 40.0f, white, DrawTransform{0.0f, 0.0f, 0.0f, true, true});
        renderer->DrawTransformedTexture(*texture, nullptr, 300.0f, 0.0f, 40.0f, 40.0f, white, DrawTransform{});  // identity: the plain draw
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        // flipX: green, red / white, blue
        EXPECT_TRUE(IsNear(PixelAt(image, 10, 10), AsPixel(texels[1]), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 30, 10), AsPixel(texels[0]), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 10, 30), AsPixel(texels[3]), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 30, 30), AsPixel(texels[2]), kBlendTolerance));
        // flipY: blue, white / red, green
        EXPECT_TRUE(IsNear(PixelAt(image, 110, 10), AsPixel(texels[2]), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 130, 10), AsPixel(texels[3]), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 110, 30), AsPixel(texels[0]), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 130, 30), AsPixel(texels[1]), kBlendTolerance));
        // both: white, blue / green, red
        EXPECT_TRUE(IsNear(PixelAt(image, 210, 10), AsPixel(texels[3]), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 230, 10), AsPixel(texels[2]), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 210, 30), AsPixel(texels[1]), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 230, 30), AsPixel(texels[0]), kBlendTolerance));
        // no flip: red, green / blue, white
        EXPECT_TRUE(IsNear(PixelAt(image, 310, 10), AsPixel(texels[0]), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 330, 30), AsPixel(texels[3]), kBlendTolerance));
    }

    TEST_F(SDLCaptureTest, ATextureTurnedByExactly90And270DegreesIsTurnedAndNotFlipped) {
        // 80 by 40, the left half red and the right half green, at (140, 140) turned about its center (180, 160): the turned box is x 160 to 200, y 120 to 200.
        // Clockwise by 90 degrees the left half goes to the top; by 270 degrees to the bottom. (On the software renderer two triangles of an upright rectangle are
        // a plain blit that only flips, so DrawGeometry() would draw this unturned.)
        const Color green{0, 255, 0, 255};
        auto texture = MakeTexture(MakeQuadrants({kRed, green, kRed, green}));
        ASSERT_TRUE(texture);
        const Color white{255, 255, 255, 255};

        renderer->Clear(kBackground);
        renderer->DrawTransformedTexture(*texture, nullptr, 140.0f, 140.0f, 80.0f, 40.0f, white, DrawTransform{90.0f, 180.0f, 160.0f});
        renderer->DrawTransformedTexture(*texture, nullptr, 440.0f, 140.0f, 80.0f, 40.0f, white, DrawTransform{270.0f, 480.0f, 160.0f});
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        // 90 degrees: red above, green below, in both columns of the turned box
        EXPECT_TRUE(IsNear(PixelAt(image, 170, 130), AsPixel(kRed), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 190, 130), AsPixel(kRed), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 170, 190), AsPixel(green), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 190, 190), AsPixel(green), kBlendTolerance));
        EXPECT_EQ(PixelAt(image, 150, 160), AsPixel(kBackground));  // the old rect is left
        EXPECT_EQ(PixelAt(image, 210, 160), AsPixel(kBackground));
        // 270 degrees: green above, red below
        EXPECT_TRUE(IsNear(PixelAt(image, 470, 130), AsPixel(green), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 490, 130), AsPixel(green), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 470, 190), AsPixel(kRed), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 490, 190), AsPixel(kRed), kBlendTolerance));
        EXPECT_EQ(PixelAt(image, 450, 160), AsPixel(kBackground));
        EXPECT_EQ(PixelAt(image, 510, 160), AsPixel(kBackground));
    }

    TEST_F(SDLCaptureTest, ATextureTurnedAboutACornerPivotLandsWhereTheTurnPutsIt) {
        // The same 80 by 40 at (140, 140) turned by 90 degrees about its top-left corner: the box is x 100 to 140, y 140 to 220, the red left half on the top
        const Color green{0, 255, 0, 255};
        auto texture = MakeTexture(MakeQuadrants({kRed, green, kRed, green}));
        ASSERT_TRUE(texture);

        renderer->Clear(kBackground);
        renderer->DrawTransformedTexture(*texture, nullptr, 140.0f, 140.0f, 80.0f, 40.0f, Color{255, 255, 255, 255}, DrawTransform{90.0f, 140.0f, 140.0f});
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        EXPECT_TRUE(IsNear(PixelAt(image, 120, 150), AsPixel(kRed), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 120, 210), AsPixel(green), kBlendTolerance));
        EXPECT_EQ(PixelAt(image, 180, 160), AsPixel(kBackground));  // the old rect is left
        EXPECT_EQ(PixelAt(image, 160, 160), AsPixel(kBackground));
    }

    TEST_F(SDLCaptureTest, AFlipIsAppliedBeforeTheRotation) {
        // Red, green / blue, white at 80 by 40, turned by 90 degrees about the center, in a box of 40 by 80 whose quadrants are 20 by 40:
        // a turn puts (top-left, top-right, bottom-left, bottom-right) at (top-right, bottom-right, top-left, bottom-left); a flip on X first swaps the columns of the picture
        const Color green{0, 255, 0, 255};
        const Color blue{0, 0, 255, 255};
        const Color white{255, 255, 255, 255};
        auto texture = MakeTexture(MakeQuadrants({kRed, green, blue, white}));
        ASSERT_TRUE(texture);

        renderer->Clear(kBackground);
        renderer->DrawTransformedTexture(*texture, nullptr, 140.0f, 140.0f, 80.0f, 40.0f, white, DrawTransform{90.0f, 180.0f, 160.0f});
        renderer->DrawTransformedTexture(*texture, nullptr, 440.0f, 140.0f, 80.0f, 40.0f, white, DrawTransform{90.0f, 480.0f, 160.0f, true, false});
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        // turned only: blue, red / white, green (top row, bottom row)
        EXPECT_TRUE(IsNear(PixelAt(image, 170, 140), AsPixel(blue), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 190, 140), AsPixel(kRed), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 170, 180), AsPixel(white), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 190, 180), AsPixel(green), kBlendTolerance));
        // flipped on X, then turned: white, green / blue, red
        EXPECT_TRUE(IsNear(PixelAt(image, 470, 140), AsPixel(white), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 490, 140), AsPixel(green), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 470, 180), AsPixel(blue), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 490, 180), AsPixel(kRed), kBlendTolerance));
    }

    TEST_F(SDLCaptureTest, ATurnedTextureUnderAViewTransformKeepsItsOrientation) {
        // Left half red, right half green, 80 by 40 at (20, 20) turned by 90 degrees about its center (60, 40): units x 40 to 80, y 0 to 80, red on the top.
        // The view maps (x, y) to (2x + 20, 2y + 10), so the box is x 100 to 180, y 10 to 170 in pixels and the old rect x 60 to 220, y 50 to 130.
        const Color green{0, 255, 0, 255};
        auto texture = MakeTexture(MakeQuadrants({kRed, green, kRed, green}));
        ASSERT_TRUE(texture);

        renderer->Clear(kBackground);
        renderer->SetViewTransform({2.0f, 20.0f, 10.0f});
        renderer->DrawTransformedTexture(*texture, nullptr, 20.0f, 20.0f, 80.0f, 40.0f, Color{255, 255, 255, 255}, DrawTransform{90.0f, 60.0f, 40.0f});
        renderer->SetViewTransform({});
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        EXPECT_TRUE(IsNear(PixelAt(image, 120, 30), AsPixel(kRed), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 160, 30), AsPixel(kRed), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 120, 150), AsPixel(green), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 160, 150), AsPixel(green), kBlendTolerance));
        EXPECT_EQ(PixelAt(image, 80, 90), AsPixel(kBackground));  // the old rect, outside the turned box
        EXPECT_EQ(PixelAt(image, 200, 90), AsPixel(kBackground));
    }

    TEST_F(SDLCaptureTest, ARotatedTextureUnderAViewTransformIsTurnedAndScaled) {
        auto texture = MakeSolidTexture(4, 4, Color{0, 255, 0, 255});
        ASSERT_TRUE(texture);

        // 100 by 50 at (0, 0) turned by 90 degrees about (50, 25) covers x 25 to 75, y -25 to 75; the view maps (x, y) to (2x + 20, 2y + 10)
        renderer->Clear(kBackground);
        renderer->SetViewTransform({2.0f, 20.0f, 10.0f});
        renderer->DrawTransformedTexture(*texture, nullptr, 0.0f, 0.0f, 100.0f, 50.0f, Color{255, 255, 255, 255}, DrawTransform{90.0f, 50.0f, 25.0f});
        renderer->SetViewTransform({});
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        EXPECT_TRUE(IsNear(PixelAt(image, 120, 150), {0, 255, 0, 255}, kBlendTolerance));  // scene (50, 70): in the turned area, below the old rect
        EXPECT_TRUE(IsNear(PixelAt(image, 120, 30), {0, 255, 0, 255}, kBlendTolerance));   // scene (50, 10)
        EXPECT_EQ(PixelAt(image, 30, 20), AsPixel(kBackground));                           // scene (5, 5): in the old rect, outside the turned one
        EXPECT_EQ(PixelAt(image, 200, 100), AsPixel(kBackground));                         // scene (90, 45): the same on the right
    }

    TEST_F(SDLCaptureTest, AClippedRectDrawsOnlyInsideTheClip) {
        renderer->Clear(kBackground);
        renderer->PushClipRect({100.0f, 50.0f, 50.0f, 50.0f});
        renderer->DrawFilledRect(0.0f, 0.0f, 400.0f, 300.0f, kRed);
        renderer->PopClipRect();
        const PixelBuffer image = PresentAndRead();

        EXPECT_EQ(PixelAt(image, 120, 70), AsPixel(kRed));
        EXPECT_EQ(PixelAt(image, 99, 70), AsPixel(kBackground));
        EXPECT_EQ(PixelAt(image, 151, 70), AsPixel(kBackground));
        EXPECT_EQ(PixelAt(image, 120, 49), AsPixel(kBackground));
        EXPECT_EQ(PixelAt(image, 120, 101), AsPixel(kBackground));
    }

    TEST_F(SDLCaptureTest, ATextureIsClippedLikeARect) {
        auto texture = MakeSolidTexture(4, 4, Color{255, 255, 255, 255});
        ASSERT_TRUE(texture);

        renderer->Clear(kBackground);
        renderer->PushClipRect({0.0f, 0.0f, 20.0f, 100.0f});
        renderer->DrawTexture(*texture, nullptr, 0.0f, 0.0f, 40.0f, 40.0f);
        renderer->PopClipRect();
        const PixelBuffer image = PresentAndRead();

        EXPECT_EQ(PixelAt(image, 10, 20), AsPixel(Color{255, 255, 255, 255}));
        EXPECT_EQ(PixelAt(image, 30, 20), AsPixel(kBackground));
    }

    TEST_F(SDLCaptureTest, PoppingTheClipDrawsEverywhereAgain) {
        renderer->Clear(kBackground);
        renderer->PushClipRect({0.0f, 0.0f, 10.0f, 10.0f});
        renderer->PopClipRect();
        renderer->DrawFilledRect(100.0f, 50.0f, 50.0f, 50.0f, kRed);
        const PixelBuffer image = PresentAndRead();

        EXPECT_EQ(PixelAt(image, 120, 70), AsPixel(kRed));
    }

    TEST_F(SDLCaptureTest, AnEmptyClipHidesTheDraws) {
        renderer->Clear(kBackground);
        renderer->PushClipRect({0.0f, 0.0f, 10.0f, 10.0f});
        renderer->PushClipRect({200.0f, 200.0f, 10.0f, 10.0f});
        renderer->DrawFilledRect(0.0f, 0.0f, 400.0f, 300.0f, kRed);
        renderer->PopClipRect();
        renderer->PopClipRect();
        const PixelBuffer image = PresentAndRead();

        EXPECT_EQ(PixelAt(image, 5, 5), AsPixel(kBackground));
        EXPECT_EQ(PixelAt(image, 205, 205), AsPixel(kBackground));
    }

    TEST_F(SDLCaptureTest, TheClipIsInOutputPixelsAndNotMovedByTheViewTransform) {
        renderer->Clear(kBackground);
        renderer->SetViewTransform({2.0f, 0.0f, 0.0f});
        renderer->PushClipRect({100.0f, 0.0f, 50.0f, 50.0f});
        renderer->DrawFilledRect(0.0f, 0.0f, 200.0f, 100.0f, kRed);  // 0..400 by 0..200 in pixels
        renderer->PopClipRect();
        renderer->SetViewTransform({});
        const PixelBuffer image = PresentAndRead();

        EXPECT_EQ(PixelAt(image, 120, 20), AsPixel(kRed));
        EXPECT_EQ(PixelAt(image, 80, 20), AsPixel(kBackground));
    }

    TEST(RendererCaptureDefaultTest, ARendererThatCannotReadItsOutputAnswersWithAnError) {
        BlindRenderer renderer;
        Optional<CaptureResult> captured;

        renderer.RequestCapture([&captured](CaptureResult result) { captured = std::move(result); });

        ASSERT_TRUE(captured.has_value());
        ASSERT_FALSE(captured->has_value());
        EXPECT_FALSE(captured->error().empty());
    }

    TEST(RendererCaptureDefaultTest, ARendererThatCannotReadATargetAnswersWithAnError) {
        BlindRenderer renderer;
        Optional<CaptureResult> captured;

        renderer.RequestTargetCapture({}, [&captured](CaptureResult result) { captured = std::move(result); });

        ASSERT_TRUE(captured.has_value());
        ASSERT_FALSE(captured->has_value());
        EXPECT_FALSE(captured->error().empty());
    }

    TEST(EncodePngTest, PngHasTheSizeOfTheImage) {
        const auto png = EncodePng(MakeImage(64, 32, kRed), 0);

        ASSERT_TRUE(png.has_value()) << png.error().c_str();
        EXPECT_EQ(png->width, 64u);
        EXPECT_EQ(png->height, 32u);
        ASSERT_GT(png->bytes.size(), 24u);
        const Array<uint8_t, 8> signature{0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
        EXPECT_TRUE(std::equal(signature.begin(), signature.end(), png->bytes.begin()));
        EXPECT_EQ(PngSize(png->bytes), (Pair<uint32_t, uint32_t>{64, 32}));
    }

    TEST(EncodePngTest, PixelsSurviveTheRoundTrip) {
        PixelBuffer image = MakeImage(8, 4, kBackground);
        const size_t marked = (static_cast<size_t>(2) * image.width + 5) * 4;  // pixel (5, 2)
        image.rgba[marked] = 200;
        image.rgba[marked + 1] = 100;
        image.rgba[marked + 2] = 50;
        image.rgba[marked + 3] = 255;

        const auto png = EncodePng(image, 0);
        ASSERT_TRUE(png.has_value()) << png.error().c_str();
        const PixelBuffer decoded = DecodePng(png->bytes);

        ASSERT_EQ(decoded.width, 8u);
        ASSERT_EQ(decoded.height, 4u);
        EXPECT_EQ(PixelAt(decoded, 5, 2), (Pixel{200, 100, 50, 255}));
        EXPECT_EQ(PixelAt(decoded, 0, 0), AsPixel(kBackground));
        EXPECT_EQ(decoded.rgba, image.rgba);
    }

    TEST(EncodePngTest, ALargeImageIsScaledDownKeepingItsProportions) {
        const auto wide = EncodePng(MakeImage(1920, 1080, kBackground), 1024);
        ASSERT_TRUE(wide.has_value()) << wide.error().c_str();
        EXPECT_EQ(wide->width, 1024u);
        EXPECT_EQ(wide->height, 576u);
        EXPECT_EQ(PngSize(wide->bytes), (Pair<uint32_t, uint32_t>{1024, 576}));

        const auto tall = EncodePng(MakeImage(100, 400, kBackground), 200);
        ASSERT_TRUE(tall.has_value()) << tall.error().c_str();
        EXPECT_EQ(tall->width, 50u);
        EXPECT_EQ(tall->height, 200u);
    }

    TEST(EncodePngTest, ScalingKeepsTheColourOfAFlatImage) {
        const auto png = EncodePng(MakeImage(400, 200, kRed), 100);
        ASSERT_TRUE(png.has_value()) << png.error().c_str();

        const PixelBuffer decoded = DecodePng(png->bytes);
        ASSERT_EQ(decoded.width, 100u);
        ASSERT_EQ(decoded.height, 50u);
        EXPECT_EQ(PixelAt(decoded, 50, 25), AsPixel(kRed));
    }

    TEST(EncodePngTest, AnImageIsNeverScaledUp) {
        const auto png = EncodePng(MakeImage(64, 64, kRed), 1024);
        ASSERT_TRUE(png.has_value()) << png.error().c_str();
        EXPECT_EQ(png->width, 64u);
        EXPECT_EQ(png->height, 64u);
    }

    TEST(EncodePngTest, ZeroMaxSideMeansNoScaling) {
        const auto png = EncodePng(MakeImage(300, 200, kRed), 0);
        ASSERT_TRUE(png.has_value()) << png.error().c_str();
        EXPECT_EQ(png->width, 300u);
        EXPECT_EQ(png->height, 200u);
    }

    TEST(EncodePngTest, ASideIsNeverScaledToNothing) {
        const auto png = EncodePng(MakeImage(4000, 1, kRed), 100);
        ASSERT_TRUE(png.has_value()) << png.error().c_str();
        EXPECT_EQ(png->width, 100u);
        EXPECT_EQ(png->height, 1u);
    }

    TEST(EncodePngTest, EmptyAndTruncatedImagesAreRefused) {
        EXPECT_FALSE(EncodePng(PixelBuffer{}, 0).has_value());

        PixelBuffer truncated = MakeImage(4, 4, kRed);
        truncated.rgba.resize(truncated.rgba.size() - 1);
        EXPECT_FALSE(EncodePng(truncated, 0).has_value());

        PixelBuffer noWidth = MakeImage(4, 4, kRed);
        noWidth.width = 0;
        EXPECT_FALSE(EncodePng(noWidth, 0).has_value());
    }

    TEST_F(ScreenshotControlTest, ScreenshotAnswersAtTheEndOfTheFrameWithAPng) {
        DrawFrame();
        Post("screenshot");
        service.Drain();
        EXPECT_TRUE(responses.empty());  // the picture is taken when the frame is presented

        renderer->Present();
        EXPECT_TRUE(responses.empty());  // and the answer goes out at the end of the frame
        service.EndFrame();

        ASSERT_EQ(responses.size(), 1u);
        ASSERT_TRUE(Result(0).IsObject());
        ASSERT_TRUE(MemberOf(Result(0), "png_base64").IsString());
        const String base64 = StringOf(Result(0), "png_base64");
        EXPECT_TRUE(StringView(base64.c_str(), base64.size()).starts_with(kPngBase64Prefix));
        const int64_t width = IntOf(Result(0), "width").value_or(0);
        const int64_t height = IntOf(Result(0), "height").value_or(0);
        EXPECT_EQ(width, 1024);  // the window of the engine config is 1920 by 1080, cut to the default 1024
        EXPECT_EQ(height, 576);
    }

    TEST_F(ScreenshotControlTest, TheAnswerHasExactlyTheKeysHeightPngBase64AndWidthInThisOrder) {
        DrawFrame();
        Post("screenshot");
        service.Drain();
        renderer->Present();
        service.EndFrame();

        ASSERT_EQ(responses.size(), 1u);
        const size_t height = lastText.find("\"height\":");
        const size_t png = lastText.find("\"png_base64\":\"");
        const size_t width = lastText.find("\"width\":");
        ASSERT_NE(height, String::npos);
        ASSERT_NE(png, String::npos);
        ASSERT_NE(width, String::npos);
        EXPECT_LT(height, png);
        EXPECT_LT(png, width);
        EXPECT_EQ(Result(0).Size(), 3u);
    }

    TEST_F(ScreenshotControlTest, MaxSizeSetsTheLongerSide) {
        DrawFrame();
        Post("screenshot", R"({"maxSize":200})");
        service.Drain();
        renderer->Present();
        service.EndFrame();

        ASSERT_EQ(responses.size(), 1u);
        ASSERT_TRUE(Result(0).IsObject());
        EXPECT_EQ(IntOf(Result(0), "width").value_or(0), 200);
        EXPECT_EQ(IntOf(Result(0), "height").value_or(0), 113);
    }

    TEST_F(ScreenshotControlTest, AScreenshotIsOfTheSimulatedOutputSize) {
        for (const auto& [simulation, expectedWidth, expectedHeight] :
             {Tuple<WindowSimulation, int64_t, int64_t>{WindowSimulation{.width = 480, .height = 480}, 480, 480}, {WindowSimulation{.width = 300, .height = 200, .density = 2.0f}, 600, 400}}) {
            ASSERT_TRUE(window->Simulate(simulation));
            responses.clear();
            DrawFrame();
            Post("screenshot");
            service.Drain();
            renderer->Present();
            service.EndFrame();

            ASSERT_EQ(responses.size(), 1u);
            ASSERT_TRUE(Result(0).IsObject());
            EXPECT_EQ(IntOf(Result(0), "width").value_or(0), expectedWidth);
            EXPECT_EQ(IntOf(Result(0), "height").value_or(0), expectedHeight);
        }
    }

    TEST_F(ScreenshotControlTest, MaxSizeOutOfRangeIsRefusedAndAsksForNoFrame) {
        service.SetManualClock(true);
        const String tooSmall = Format(R"({{"maxSize":{}}})", static_cast<int64_t>(kMinScreenshotSize) - 1);
        const String tooLarge = Format(R"({{"maxSize":{}}})", static_cast<int64_t>(kMaxScreenshotSize) + 1);
        for (const StringView params : {StringView(tooSmall.c_str(), tooSmall.size()), StringView(tooLarge.c_str(), tooLarge.size()), StringView(R"({"maxSize":100.5})"),
                                        StringView(R"({"maxSize":"big"})"), StringView(R"({"maxSize":null})")}) {
            Post("screenshot", params);
        }
        service.Drain();

        ASSERT_EQ(responses.size(), 5u);
        for (const ControlReply& response : responses) {
            EXPECT_EQ(response.ErrorCode(), "invalid_params");
        }
        EXPECT_FALSE(service.IsStepDue());
    }

    TEST_F(ScreenshotControlTest, AMaxSizePastADoubleIsInvalidParamsNotAParseError) {
        service.SetManualClock(true);
        service.Post(R"({"id":1,"method":"screenshot","params":{"maxSize":1e999}})", [this](String text) { responses.emplace_back(StringView(text.c_str(), text.size())); });
        service.Drain();

        ASSERT_EQ(responses.size(), 1u);
        EXPECT_EQ(responses[0].ErrorCode(), "invalid_params");
        EXPECT_FALSE(service.IsStepDue());
    }

    TEST_F(ScreenshotControlTest, TheLargestAndSmallestSizesAreAccepted) {
        for (const uint32_t size : {kMinScreenshotSize, kMaxScreenshotSize}) {
            DrawFrame();
            const String params = Format(R"({{"maxSize":{}}})", size);
            Post("screenshot", StringView(params.c_str(), params.size()));
            service.Drain();
            renderer->Present();
            service.EndFrame();
        }

        ASSERT_EQ(responses.size(), 2u);
        EXPECT_EQ(IntOf(Result(0), "width").value_or(0), static_cast<int64_t>(kMinScreenshotSize));
        EXPECT_TRUE(Result(1).IsObject());
    }

    TEST_F(ScreenshotControlTest, OnTheManualClockAScreenshotIsOneFrameOfZeroSeconds) {
        service.SetManualClock(true);
        Post("screenshot");
        service.Drain();

        ASSERT_TRUE(service.IsStepDue());
        EXPECT_EQ(service.GetStepSeconds(), 0.0);

        DrawFrame();
        renderer->Present();
        service.EndFrame();
        EXPECT_FALSE(service.IsStepDue());
        ASSERT_EQ(responses.size(), 1u);
        EXPECT_TRUE(Result(0).IsObject());
    }

    TEST_F(ScreenshotControlTest, ScreenshotFailsWhenNoFrameWasPresented) {
        Post("screenshot");
        service.Drain();

        service.EndFrame();  // the frame ended without a present

        ASSERT_EQ(responses.size(), 1u);
        EXPECT_EQ(responses[0].ErrorCode(), "capture_failed");
    }

    TEST_F(ScreenshotControlTest, ScreenshotFailsAtOnceWhereTheRendererCannotCapture) {
        CoreManager::GetRendererManager().SetRenderer(New<BlindRenderer>());
        Post("screenshot");
        service.Drain();

        ASSERT_EQ(responses.size(), 1u);  // refused in the handler: no frame is waited for
        EXPECT_EQ(responses[0].ErrorCode(), "capture_failed");
        EXPECT_FALSE(service.IsStepDue());
    }

    TEST_F(ScreenshotControlTest, ScreenshotFailsWithoutARenderer) {
        CoreManager::GetRendererManager().SetRenderer({});
        Post("screenshot");
        service.Drain();

        ASSERT_EQ(responses.size(), 1u);
        EXPECT_EQ(responses[0].ErrorCode(), "capture_failed");
    }

    TEST_F(ScreenshotControlTest, ARequestBehindAScreenshotWaitsForItsFrame) {
        service.RegisterHandler("after", [](ControlCall& call) {
            call.Reply([](JsonWriter& writer) {
                writer.BeginObject();
                writer.EndObject();
            });
        });
        DrawFrame();
        Post("screenshot");
        Post("after");
        service.Drain();
        EXPECT_TRUE(responses.empty());

        renderer->Present();
        service.EndFrame();
        service.Drain();

        ASSERT_EQ(responses.size(), 2u);
        EXPECT_TRUE(Result(0).IsObject());
        EXPECT_EQ(responses[1].IdText(), "2");
    }

    TEST_F(SDLBatchCaptureTest, ByDefaultTheSoftwareRendererBatchesOnlyWhatWasProvedExact) {
        EXPECT_TRUE(renderer->IsBatchingEnabled());
        EXPECT_TRUE(renderer->IsBatchOnlyExactDraws());

        auto texture = MakeSolidTexture(8, 8, kRed);
        ASSERT_TRUE(texture);
        const Color white{255, 255, 255, 255};
        renderer->Clear(kBackground);
        renderer->TakeRenderCounters();

        renderer->DrawFilledRect(10.0f, 10.0f, 20.0f, 20.0f, kRed);                   // batched: whole pixels, opaque
        renderer->DrawFilledRect(40.0f, 10.0f, 20.0f, 20.0f, kRed);                   // the same batch
        renderer->DrawFilledRect(10.5f, 50.0f, 20.0f, 20.0f, kRed);                   // a fractional edge: drawn at once
        renderer->DrawFilledRect(40.0f, 50.0f, 20.0f, 20.0f, Color{255, 0, 0, 128});  // translucent straight alpha: drawn at once
        renderer->DrawTexture(*texture, nullptr, 70.0f, 10.0f, 8.0f, 8.0f, white);    // a textured quad: drawn at once
        renderer->DrawTransformedTexture(*texture, nullptr, 70.0f, 30.0f, 8.0f, 8.0f, white, DrawTransform{30.0f, 74.0f, 34.0f});
        renderer->DrawTransformedRect(90.0f, 10.0f, 20.0f, 20.0f, Color{255, 0, 0, 128}, DrawTransform{30.0f, 100.0f, 20.0f});  // geometry either way: batched
        renderer->Flush();

        const RenderCounters counters = renderer->TakeRenderCounters();
        EXPECT_EQ(counters.primitives, 7u);
        EXPECT_EQ(counters.drawCalls, 6u);  // the batch of two rects, the four draws made at once, the batch of the transformed rect
    }

    TEST_F(SDLBatchCaptureTest, WholePixelRectsAreByteEqualBatched) {
        // The class the software gate lets through: positive size, edges on whole output pixels, opaque or additive or multiplied
        for (const BlendMode mode : {BlendMode::Alpha, BlendMode::Add, BlendMode::Multiply}) {
            for (const bool opaque : {true, false}) {
                if (mode == BlendMode::Alpha && !opaque) {
                    continue;  // translucent straight alpha is outside the class
                }
                const size_t differing = DifferingPixels([&] {
                    ScopedBlendMode blend(*renderer, mode);
                    uint32_t seed = 12345;
                    const auto next = [&seed] {
                        seed = seed * 1664525u + 1013904223u;
                        return (seed >> 8) & 0xFFFF;
                    };
                    for (int i = 0; i < 100; ++i) {
                        const Color color{static_cast<uint8_t>(next()), static_cast<uint8_t>(next()), static_cast<uint8_t>(next()), opaque ? uint8_t{255} : static_cast<uint8_t>(next())};
                        renderer->DrawFilledRect(static_cast<float>(next() % 300), static_cast<float>(next() % 300), static_cast<float>(1 + next() % 120), static_cast<float>(1 + next() % 120), color);
                    }
                });
                EXPECT_EQ(differing, 0u) << "mode " << static_cast<int>(mode) << (opaque ? " opaque" : " translucent");
            }
        }
    }

    TEST_F(SDLBatchCaptureTest, WholePixelRectsUnderAViewTransformAndAClipAreByteEqualBatched) {
        const size_t differing = DifferingPixels([&] {
            renderer->SetViewTransform(ViewTransform{2.0f, 7.0f, 3.0f});
            renderer->PushClipRect(Rect{30.5f, 20.0f, 100.0f, 80.0f});  // grown to whole pixels by the backend
            renderer->DrawFilledRect(10.0f, 10.0f, 40.0f, 30.0f, Color{200, 100, 50, 255});
            renderer->DrawFilledRect(30.0f, 20.0f, 40.0f, 30.0f, Color{20, 200, 50, 255});
            renderer->PopClipRect();
            renderer->DrawFilledRect(90.0f, 60.0f, 40.0f, 30.0f, Color{20, 20, 250, 255});
            renderer->SetViewTransform({});
        });
        EXPECT_EQ(differing, 0u);
    }

    TEST_F(SDLBatchCaptureTest, TransformedRectsAreByteEqualBatched) {
        // Geometry in both forms, so the translucent straight-alpha colors that the plain rect path rounds differently are equal here
        for (const BlendMode mode : {BlendMode::Alpha, BlendMode::Add, BlendMode::Multiply}) {
            const size_t differing = DifferingPixels([&] {
                ScopedBlendMode blend(*renderer, mode);
                renderer->DrawTransformedRect(20.0f, 20.0f, 80.0f, 40.0f, Color{200, 100, 50, 180}, DrawTransform{30.0f, 60.0f, 40.0f});
                renderer->DrawTransformedRect(60.0f, 30.0f, 80.0f, 40.0f, Color{20, 200, 50, 90}, DrawTransform{90.0f, 100.0f, 50.0f});
                renderer->DrawTransformedRect(40.0f, 50.0f, 60.5f, 40.25f, Color{20, 20, 250, 200}, DrawTransform{217.0f, 70.0f, 70.0f});
            });
            EXPECT_EQ(differing, 0u) << "mode " << static_cast<int>(mode);
        }
    }

    TEST_F(SDLBatchCaptureTest, TexturedDrawsAreImmediateByDefaultSoTheirPixelsDoNotChange) {
        // The traps of the software triangle path (shrunk texels, a quad turned by 90 degrees taken for a blit) are why the gate keeps every textured quad out
        const Color white{255, 255, 255, 255};
        auto texture = MakeTexture(MakeQuadrants({kRed, Color{0, 255, 0, 255}, Color{0, 0, 255, 255}, white}));
        ASSERT_TRUE(texture);
        const size_t differing = DifferingPixels([&] {
            renderer->DrawFilledRect(0.0f, 0.0f, 400.0f, 300.0f, Color{60, 60, 60, 255});
            renderer->DrawTexture(*texture, nullptr, 20.0f, 20.0f, 8.0f, 8.0f, white);
            renderer->DrawTexture(*texture, nullptr, 60.0f, 20.0f, 40.0f, 40.0f, Color{255, 120, 30, 200});
            renderer->DrawTransformedTexture(*texture, nullptr, 120.0f, 20.0f, 40.0f, 40.0f, white, DrawTransform{0.0f, 0.0f, 0.0f, true, false});
            renderer->DrawTransformedTexture(*texture, nullptr, 180.0f, 20.0f, 80.0f, 40.0f, white, DrawTransform{90.0f, 220.0f, 40.0f});
            renderer->DrawTransformedTexture(*texture, nullptr, 280.0f, 20.0f, 80.0f, 40.0f, white, DrawTransform{270.0f, 320.0f, 40.0f});
            renderer->DrawTransformedTexture(*texture, nullptr, 20.0f, 100.0f, 40.0f, 40.0f, white, DrawTransform{30.0f, 40.0f, 120.0f});
            renderer->DrawFilledRect(10.0f, 150.0f, 100.0f, 20.0f, Color{200, 100, 50, 255});
        });
        EXPECT_EQ(differing, 0u);
    }

    TEST_F(SDLBatchCaptureTest, ARectAGeometryDrawAndAnotherRectKeepTheirOrder) {
        const Color green{0, 255, 0, 255};
        const Color blue{0, 0, 255, 255};
        renderer->Clear(kBackground);
        renderer->DrawFilledRect(10.0f, 10.0f, 60.0f, 60.0f, kRed);
        const GeometryQuad quad = Quad(40.0f, 40.0f, 100.0f, 100.0f, green);
        renderer->DrawGeometry(nullptr, {quad.vertices.data(), quad.vertices.size()}, {quad.indices.data(), quad.indices.size()}, 0.0f, 0.0f);
        renderer->DrawFilledRect(60.0f, 60.0f, 20.0f, 20.0f, blue);
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        EXPECT_EQ(PixelAt(image, 20, 20), AsPixel(kRed));
        EXPECT_EQ(PixelAt(image, 50, 50), AsPixel(green));  // over the first rect
        EXPECT_EQ(PixelAt(image, 70, 70), AsPixel(blue));   // over the geometry
        EXPECT_EQ(PixelAt(image, 90, 90), AsPixel(green));
    }

    TEST_F(SDLBatchCaptureTest, GeometryBetweenRectsIsByteEqualBatchedBecauseTheSoftwareRendererDrawsItAtOnce) {
        const IntrusivePtr<ITexture> texture = MakeTexture(MakeQuadrants({kRed, Color{0, 255, 0, 255}, Color{0, 0, 255, 255}, kWhite}));
        ASSERT_TRUE(texture);
        const GeometryQuad shade = Quad(40.0f, 40.0f, 100.5f, 100.25f, Color{0, 255, 0, 128});
        const GeometryQuad picture = Quad(120.0f, 40.0f, 160.0f, 80.0f, kWhite);
        const auto scene = [&] {
            renderer->DrawFilledRect(10.0f, 10.0f, 60.0f, 60.0f, kRed);
            renderer->DrawGeometry(nullptr, {shade.vertices.data(), shade.vertices.size()}, {shade.indices.data(), shade.indices.size()}, 0.0f, 0.0f);
            renderer->DrawFilledRect(60.0f, 60.0f, 20.0f, 20.0f, kRed);
            renderer->DrawGeometry(texture.Get(), {picture.vertices.data(), picture.vertices.size()}, {picture.indices.data(), picture.indices.size()}, 0.0f, 0.0f);
            renderer->DrawFilledRect(150.0f, 70.0f, 20.0f, 20.0f, kRed);
        };
        EXPECT_EQ(DifferingPixels(scene), 0u);

        renderer->TakeRenderCounters();
        Render(true, scene);
        EXPECT_EQ(renderer->TakeRenderCounters().GetBatchBreaks(BatchBreak::Unbatched), 2u);
    }

    TEST_F(SDLBatchCaptureTest, GatheredGeometryChoosesTheMipLevelOfEachTriangleAsGeometryDrawnAtOnce) {
        renderer->SetBatchOnlyExactDraws(false);
        const IntrusivePtr<ITexture> texture = MakeTexture(MakeBlockPattern());
        ASSERT_TRUE(texture);
        const GeometryQuad shrunk = Quad(8.0f, 8.0f, 8.0f + kShrunkSide, 8.0f + kShrunkSide, kWhite);
        const GeometryQuad whole = Quad(80.0f, 8.0f, 80.0f + kLargeSide, 8.0f + kLargeSide, kWhite);
        const auto scene = [&] {
            for (const GeometryQuad* quad : {&shrunk, &whole}) {
                renderer->DrawGeometry(texture.Get(), {quad->vertices.data(), quad->vertices.size()}, {quad->indices.data(), quad->indices.size()}, 0.0f, 0.0f);
            }
        };
        EXPECT_EQ(DifferingPixels(scene), 0u);

        renderer->TakeRenderCounters();
        const PixelBuffer image = Render(true, scene);
        EXPECT_EQ(renderer->TakeRenderCounters().drawCalls, 1u);
        ASSERT_FALSE(image.rgba.empty());
        ExpectPatternAverage(image, 8, 8);
    }

    TEST_F(SDLBatchCaptureTest, AClipChangeSplitsTheBatchAndEachPartKeepsItsClip) {
        const size_t differing = DifferingPixels([&] {
            renderer->DrawFilledRect(10.0f, 10.0f, 100.0f, 100.0f, kRed);
            renderer->PushClipRect(Rect{30.0f, 30.0f, 40.0f, 40.0f});
            renderer->DrawFilledRect(0.0f, 0.0f, 200.0f, 200.0f, Color{0, 255, 0, 255});
            renderer->PushClipRect(Rect{50.0f, 50.0f, 40.0f, 40.0f});
            renderer->DrawFilledRect(0.0f, 0.0f, 200.0f, 200.0f, Color{0, 0, 255, 255});
            renderer->PopClipRect();
            renderer->PopClipRect();
            renderer->DrawFilledRect(100.0f, 100.0f, 30.0f, 30.0f, Color{255, 255, 0, 255});
        });
        EXPECT_EQ(differing, 0u);
    }

    TEST_F(SDLBatchCaptureTest, TheBackendCountsWhyItsBatchesEndedAndWhatItUploaded) {
        // Position, color and UV, handed to SDL as floats
        constexpr uint64_t kSdlVertexBytes = 8 * sizeof(float);
        constexpr uint64_t kQuadBytes = 4 * kSdlVertexBytes + 6 * sizeof(int);
        renderer->Clear(kBackground);
        renderer->TakeRenderCounters();

        ASSERT_TRUE(MakeSolidTexture(8, 4, kRed));
        renderer->DrawFilledRect(10.0f, 10.0f, 20.0f, 20.0f, kRed);
        renderer->DrawFilledRect(40.0f, 10.0f, 20.0f, 20.0f, kRed);
        renderer->DrawFilledRect(10.5f, 50.0f, 20.0f, 20.0f, kRed);  // a fractional edge: drawn at once, hands over no geometry
        renderer->DrawFilledRect(40.0f, 50.0f, 20.0f, 20.0f, kRed);
        renderer->PushClipRect(Rect{0.0f, 0.0f, 50.0f, 50.0f});
        renderer->PopClipRect();

        const RenderCounters counters = renderer->TakeRenderCounters();
        EXPECT_EQ(counters.drawCalls, 3u);
        EXPECT_EQ(counters.GetBatchBreaks(BatchBreak::Unbatched), 1u);
        EXPECT_EQ(counters.GetBatchBreaks(BatchBreak::Clip), 1u);
        EXPECT_EQ(counters.geometryUploadBytes, 3 * kQuadBytes);
        EXPECT_EQ(counters.textureUploadBytes, (8u * 4u + 4u * 2u + 2u * 1u + 1u * 1u) * 4u);
    }

    TEST_F(SDLBatchCaptureTest, BatchingDoesNotChangeTheCountOfPrimitives) {
        renderer->Clear(kBackground);
        renderer->SetBatchingEnabled(true);
        renderer->TakeRenderCounters();
        for (int i = 0; i < 10; ++i) {
            renderer->DrawFilledRect(static_cast<float>(i * 12), 10.0f, 10.0f, 10.0f, kRed);
        }
        renderer->Flush();
        const RenderCounters batched = renderer->TakeRenderCounters();

        renderer->SetBatchingEnabled(false);
        for (int i = 0; i < 10; ++i) {
            renderer->DrawFilledRect(static_cast<float>(i * 12), 10.0f, 10.0f, 10.0f, kRed);
        }
        const RenderCounters plain = renderer->TakeRenderCounters();

        EXPECT_EQ(batched.primitives, 10u);
        EXPECT_EQ(batched.drawCalls, 1u);
        EXPECT_EQ(batched.triangles, plain.triangles);
        EXPECT_EQ(plain.primitives, 10u);
        EXPECT_EQ(plain.drawCalls, 10u);
    }

    /// The textured classes are batched only when the gate is lifted: a block of the batched image is where the immediate draw puts it
    class SDLBatchedTextureTest : public SDLBatchCaptureTest {
    protected:
        void SetUp() override {
            SDLBatchCaptureTest::SetUp();
            if (IsSkipped()) {
                return;
            }
            renderer->SetBatchOnlyExactDraws(false);
            texture = MakeTexture(MakeQuadrants(kBlocks));
        }

        /// The centers of the four blocks of a quad drawn at @p rect turned by @p degrees about @p pivot, in the order of the blocks
        static Array<Vec2, 4> BlockCenters(const Rect& rect, float degrees, float pivotX, float pivotY) {
            const float radians = degrees * kPi / kHalfTurnDegrees;
            const float cosine = std::cos(radians);
            const float sine = std::sin(radians);
            Array<Vec2, 4> centers;
            for (size_t i = 0; i < centers.size(); ++i) {
                const float x = rect.x + rect.w * (i % 2 == 0 ? 0.25f : 0.75f) - pivotX;
                const float y = rect.y + rect.h * (i / 2 == 0 ? 0.25f : 0.75f) - pivotY;
                centers[i] = Vec2{pivotX + x * cosine - y * sine, pivotY + x * sine + y * cosine};
            }
            return centers;
        }

        /// Draws @p scene unbatched and batched and expects every block center to hold the same color (within the blend rounding)
        void ExpectSameBlocks(const Array<Vec2, 4>& centers, FunctionRef<void()> scene) {
            const PixelBuffer plain = Render(false, scene);
            const PixelBuffer batched = Render(true, scene);
            ASSERT_FALSE(plain.rgba.empty());
            ASSERT_FALSE(batched.rgba.empty());
            for (const Vec2& center : centers) {
                const auto x = static_cast<uint32_t>(center.x);
                const auto y = static_cast<uint32_t>(center.y);
                EXPECT_TRUE(IsNear(PixelAt(batched, x, y), PixelAt(plain, x, y), kBlendTolerance)) << "at (" << x << ", " << y << ")";
            }
        }

        static constexpr float kPi = 3.14159265f;
        static constexpr float kHalfTurnDegrees = 180.0f;
        static inline const Array<Color, 4> kBlocks = {Color{255, 0, 0, 255}, Color{0, 255, 0, 255}, Color{0, 0, 255, 255}, Color{255, 255, 255, 255}};
        const Color white{255, 255, 255, 255};
        IntrusivePtr<ITexture> texture;
    };

    TEST_F(SDLBatchedTextureTest, AWholeTextureAndASourceRectLandWhereTheImmediateDrawPutsThem) {
        ASSERT_TRUE(texture);
        const Rect whole{100.0f, 60.0f, 80.0f, 80.0f};
        ExpectSameBlocks(BlockCenters(whole, 0.0f, 0.0f, 0.0f), [&] { renderer->DrawTexture(*texture, nullptr, whole.x, whole.y, whole.w, whole.h, white); });

        // The red block alone, stretched: every sample is red
        const Rect red{0.0f, 0.0f, 4.0f, 4.0f};
        const PixelBuffer image = Render(true, [&] { renderer->DrawTexture(*texture, &red, 100.0f, 60.0f, 80.0f, 80.0f, white); });
        EXPECT_TRUE(IsNear(PixelAt(image, 120, 80), AsPixel(kBlocks[0]), kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 160, 120), AsPixel(kBlocks[0]), kBlendTolerance));
    }

    TEST_F(SDLBatchedTextureTest, ATintAndAHalfOpacityAreInTheBatchedColors) {
        ASSERT_TRUE(texture);
        const Rect rect{100.0f, 60.0f, 80.0f, 80.0f};
        const Color tint{255, 120, 30, 200};
        ExpectSameBlocks(BlockCenters(rect, 0.0f, 0.0f, 0.0f), [&] { renderer->DrawTexture(*texture, nullptr, rect.x, rect.y, rect.w, rect.h, tint); });
        ExpectSameBlocks(BlockCenters(rect, 0.0f, 0.0f, 0.0f), [&] {
            ScopedOpacity opacity(*renderer, 0.5f);
            renderer->DrawTexture(*texture, nullptr, rect.x, rect.y, rect.w, rect.h, white);
        });
    }

    TEST_F(SDLBatchedTextureTest, AFlippedAndATurnedQuadShowTheirBlocksWhereTheImmediateDrawPutsThem) {
        ASSERT_TRUE(texture);
        const Rect rect{100.0f, 60.0f, 80.0f, 80.0f};
        ExpectSameBlocks(BlockCenters(rect, 0.0f, 0.0f, 0.0f),
                         [&] { renderer->DrawTransformedTexture(*texture, nullptr, rect.x, rect.y, rect.w, rect.h, white, DrawTransform{0.0f, 0.0f, 0.0f, true, false}); });
        ExpectSameBlocks(BlockCenters(rect, 0.0f, 0.0f, 0.0f),
                         [&] { renderer->DrawTransformedTexture(*texture, nullptr, rect.x, rect.y, rect.w, rect.h, white, DrawTransform{0.0f, 0.0f, 0.0f, false, true}); });
        const float pivotX = rect.x + rect.w * 0.5f;
        const float pivotY = rect.y + rect.h * 0.5f;
        ExpectSameBlocks(BlockCenters(rect, 30.0f, pivotX, pivotY),
                         [&] { renderer->DrawTransformedTexture(*texture, nullptr, rect.x, rect.y, rect.w, rect.h, white, DrawTransform{30.0f, pivotX, pivotY}); });
    }

    TEST_F(SDLBatchedTextureTest, AnAdditiveDrawThenAnAlphaDrawOfOneTextureDoNotShareABlendMode) {
        ASSERT_TRUE(texture);
        const Rect first{20.0f, 20.0f, 80.0f, 80.0f};
        const Rect second{200.0f, 20.0f, 80.0f, 80.0f};
        const auto scene = [&] {
            renderer->DrawFilledRect(0.0f, 0.0f, 400.0f, 200.0f, Color{60, 60, 60, 255});
            {
                ScopedBlendMode blend(*renderer, BlendMode::Add);
                renderer->DrawTexture(*texture, nullptr, first.x, first.y, first.w, first.h, white);
            }
            renderer->DrawTexture(*texture, nullptr, second.x, second.y, second.w, second.h, white);
        };
        Array<Vec2, 4> centers = BlockCenters(first, 0.0f, 0.0f, 0.0f);
        const Array<Vec2, 4> later = BlockCenters(second, 0.0f, 0.0f, 0.0f);
        ExpectSameBlocks(centers, scene);
        ExpectSameBlocks(later, scene);
    }

    TEST_F(SDLBatchedTextureTest, QuadsOfOneTextureAreOneSubmission) {
        ASSERT_TRUE(texture);
        renderer->Clear(kBackground);
        renderer->SetBatchingEnabled(true);
        renderer->TakeRenderCounters();
        for (int i = 0; i < 5; ++i) {
            renderer->DrawTexture(*texture, nullptr, static_cast<float>(i * 20), 10.0f, 16.0f, 16.0f, white);
        }
        renderer->Flush();
        const RenderCounters counters = renderer->TakeRenderCounters();
        EXPECT_EQ(counters.primitives, 5u);
        EXPECT_EQ(counters.drawCalls, 1u);
        EXPECT_EQ(counters.textureSwitches, 1u);
    }

    TEST_F(SDLCaptureTest, ADeviceResetMakesTheFileTexturesAndTheTargetsAgain) {
        CoreManager::GetRendererManager().SetRenderer(renderer);
        const Path file = TestTempPath("device_reset") / "texture.png";
        MakeDirectory(file.Parent());
        const ScopedContentMount mount(file.Parent());
        const std::expected<PngImage, String> png = EncodePng(MakeImage(8, 8, kRed), 0);
        ASSERT_TRUE(png) << png.error().c_str();
        WriteFile(file, StringView(reinterpret_cast<const char*>(png->bytes.data()), png->bytes.size()));
        ResourceManager& resources = CoreManager::GetResourceManager();
        const ResourceHandle<ITexture> texture = resources.Load<ITexture>(file.CStr());
        ASSERT_TRUE(texture);
        const void* before = texture->GetNativeHandle();
        const IntrusivePtr<IRenderTarget> target = renderer->CreateRenderTarget(16, 16);
        ASSERT_TRUE(target);

        SDLEvents::RenderDeviceResetEvent::Emit(false);
        EXPECT_NE(texture->GetNativeHandle(), nullptr);
        EXPECT_NE(target->GetImGuiTextureId(), nullptr) << "a target keeps its size and gets a new texture";

        renderer->Clear(kBackground);
        renderer->DrawTexture(*texture, nullptr, 100.0f, 50.0f, 64.0f, 64.0f);
        const PixelBuffer image = PresentAndRead();
        EXPECT_EQ(PixelAt(image, 130, 80), AsPixel(kRed)) << "the handle the holders keep draws the file again (it was " << before << ")";

        resources.Evict(file.CStr());
        CoreManager::GetRendererManager().SetRenderer({});
        RemoveDirectory(file.Parent());
    }

    namespace {

        enum class ResetPhase { Drop, Make };

        struct ResetNote {
            ResetPhase phase;
            String listener;
            bool targetsOnly;
        };

        /// A game's side of a device reset: notes both phases in a shared list and runs a hook per phase
        class ResetListener : public SubscriptionHolder {
        public:
            ResetListener(String name, Vector<ResetNote>& notes) : _name(std::move(name)), _notes(notes) {
                Subscribe<RenderEvents::DeviceResetEvent, &ResetListener::OnDrop>(this);
                Subscribe<RenderEvents::DeviceRestoredEvent, &ResetListener::OnMake>(this);
            }

            MoveOnlyFunction<void()> onDrop;
            MoveOnlyFunction<void()> onMake;

        private:
            void OnDrop(const RenderEvents::DeviceResetEvent& event) {
                _notes.push_back({ResetPhase::Drop, _name, event.targetsOnly});
                if (onDrop) {
                    onDrop();
                }
            }

            void OnMake(const RenderEvents::DeviceRestoredEvent& event) {
                _notes.push_back({ResetPhase::Make, _name, event.targetsOnly});
                if (onMake) {
                    onMake();
                }
            }

            String _name;
            Vector<ResetNote>& _notes;
        };

        const Color kBlue{0, 0, 255, 255};

    }  // namespace

    /// The `early` listener is made with the fixture, before SDLCaptureTest::SetUp() makes the backend and so before the backend subscribes; the cases hold in any order of the listeners
    class SDLDeviceResetOrderTest : public SDLCaptureTest {
    protected:
        void SetUp() override {
            SDLCaptureTest::SetUp();
            if (IsSkipped()) {
                return;
            }
            previousRenderer = CoreManager::GetRenderer();
            CoreManager::GetRendererManager().SetRenderer(renderer);
        }

        void TearDown() override {
            if (!_file.Empty()) {
                CoreManager::GetResourceManager().Evict(_file.CStr());
                RemoveDirectory(_file.Parent());
            }
            CoreManager::GetRendererManager().SetRenderer(previousRenderer);
            SDLCaptureTest::TearDown();
        }

        /// A file texture of the resource cache, one color, whose holders keep one handle through a reset
        ResourceHandle<ITexture> LoadFileTexture(const Color& color) {
            _file = TestTempPath("device_reset_order") / "texture.png";
            MakeDirectory(_file.Parent());
            _mount.emplace(_file.Parent());
            const std::expected<PngImage, String> png = EncodePng(MakeImage(8, 8, color), 0);
            if (!png) {
                ADD_FAILURE() << png.error().c_str();
                return {};
            }
            WriteFile(_file, StringView(reinterpret_cast<const char*>(png->bytes.data()), png->bytes.size()));
            return CoreManager::GetResourceManager().Load<ITexture>(_file.CStr());
        }

        Vector<ResetNote> notes;
        ResetListener early{"early", notes};
        IntrusivePtr<IRenderer> previousRenderer;

    private:
        Path _file;
        Optional<ScopedContentMount> _mount;
    };

    TEST_F(SDLDeviceResetOrderTest, EveryListenerDropsBeforeAnyMakes) {
        ResetListener late("late", notes);

        SDLEvents::RenderDeviceResetEvent::Emit(false);

        ASSERT_EQ(notes.size(), 4u);
        for (const char* name : {"early", "late"}) {
            size_t drops = 0;
            size_t makes = 0;
            for (const ResetNote& note : notes) {
                if (note.listener == name) {
                    (note.phase == ResetPhase::Drop ? drops : makes) += 1;
                }
            }
            EXPECT_EQ(drops, 1u) << name;
            EXPECT_EQ(makes, 1u) << name;
        }
        for (size_t i = 0; i < 2; ++i) {
            EXPECT_EQ(notes[i].phase, ResetPhase::Drop) << "note " << i;
            EXPECT_EQ(notes[i + 2].phase, ResetPhase::Make) << "note " << i + 2;
            EXPECT_FALSE(notes[i].targetsOnly);
            EXPECT_FALSE(notes[i + 2].targetsOnly);
        }
    }

    TEST_F(SDLDeviceResetOrderTest, ADroppedHandleDoesNotFreeALiveTexture) {
        const ResourceHandle<ITexture> file = LoadFileTexture(kBlue);
        ASSERT_TRUE(file);
        IntrusivePtr<ITexture> held = MakeSolidTexture(8, 8, kRed);
        ASSERT_TRUE(held);
        early.onDrop = [&held] { held.Reset(); };
        early.onMake = [this, &held] { held = MakeSolidTexture(8, 8, kRed); };
        ResetListener late("late", notes);

        SDLEvents::RenderDeviceResetEvent::Emit(false);

        ASSERT_TRUE(held);
        renderer->Clear(kBackground);
        renderer->DrawTexture(*file, nullptr, 100.0f, 50.0f, 64.0f, 64.0f);
        renderer->DrawTexture(*held, nullptr, 200.0f, 50.0f, 64.0f, 64.0f);
        const PixelBuffer image = PresentAndRead();
        EXPECT_EQ(PixelAt(image, 130, 80), AsPixel(kBlue)) << "the file texture survived the drop of another handle";
        EXPECT_EQ(PixelAt(image, 230, 80), AsPixel(kRed)) << "the texture made in the second phase draws";
        early.onDrop = nullptr;
        early.onMake = nullptr;
    }

    TEST_F(SDLDeviceResetOrderTest, TheRendererIsWholeWhenTheSecondPhaseRuns) {
        const ResourceHandle<ITexture> file = LoadFileTexture(kBlue);
        ASSERT_TRUE(file);
        const IntrusivePtr<IRenderTarget> target = renderer->CreateRenderTarget(16, 16);
        ASSERT_TRUE(target);
        size_t checked = 0;
        ResetListener late("late", notes);
        late.onMake = [&] {
            EXPECT_NE(file->GetNativeHandle(), nullptr);
            EXPECT_NE(target->GetImGuiTextureId(), nullptr);
            EXPECT_TRUE(MakeSolidTexture(4, 4, kRed));
            ++checked;
        };

        SDLEvents::RenderDeviceResetEvent::Emit(false);

        EXPECT_EQ(checked, 1u);
    }

    TEST_F(SDLDeviceResetOrderTest, ATargetsOnlyResetReachesBothPhasesAndKeepsTheFileTextures) {
        const ResourceHandle<ITexture> file = LoadFileTexture(kBlue);
        ASSERT_TRUE(file);
        const void* before = file->GetNativeHandle();
        ASSERT_NE(before, nullptr);
        ResetListener late("late", notes);

        SDLEvents::RenderDeviceResetEvent::Emit(true);

        ASSERT_EQ(notes.size(), 4u);
        for (const ResetNote& note : notes) {
            EXPECT_TRUE(note.targetsOnly) << note.listener;
        }
        EXPECT_EQ(notes[0].phase, ResetPhase::Drop);
        EXPECT_EQ(notes[1].phase, ResetPhase::Drop);
        EXPECT_EQ(notes[2].phase, ResetPhase::Make);
        EXPECT_EQ(notes[3].phase, ResetPhase::Make);
        EXPECT_EQ(file->GetNativeHandle(), before);
    }

    TEST_F(SDLDeviceResetOrderTest, WithNoRendererNothingIsReset) {
        ResetListener late("late", notes);
        renderer->Destroy();

        SDLEvents::RenderDeviceResetEvent::Emit(false);

        EXPECT_TRUE(notes.empty());
    }

    TEST_F(SDLCaptureTest, ATextureHasItsWholeMipChainUnlessItAsksForNone) {
        const PixelBuffer pattern = MakeBlockPattern();
        renderer->TakeRenderCounters();
        const IntrusivePtr<ITexture> full = MakeTexture(pattern);
        const IntrusivePtr<ITexture> single = MakeTexture(pattern, TextureMips::None());
        ASSERT_TRUE(full);
        ASSERT_TRUE(single);

        EXPECT_EQ(full->GetMipLevelCount(), kLargeLevels);
        EXPECT_EQ(single->GetMipLevelCount(), 1u);
        const uint64_t fullBytes = MipChain::ChainBytes(kLargeSide, kLargeSide, kLargeLevels);
        EXPECT_EQ(full->GetMemoryUsage(), fullBytes);
        EXPECT_EQ(single->GetMemoryUsage(), pattern.rgba.size());
        EXPECT_EQ(renderer->TakeRenderCounters().textureUploadBytes, fullBytes + pattern.rgba.size());
    }

    TEST_F(SDLCaptureTest, AShrunkTextureShowsTheAverageOfItsTexels) {
        const IntrusivePtr<ITexture> texture = MakeTexture(MakeBlockPattern());
        ASSERT_TRUE(texture);
        const GeometryQuad quad = Quad(72.0f, 8.0f, 72.0f + kShrunkSide, 8.0f + kShrunkSide, kWhite);

        renderer->Clear(kBackground);
        renderer->DrawTexture(*texture, nullptr, 8.0f, 8.0f, kShrunkSide, kShrunkSide);
        renderer->DrawTransformedTexture(*texture, nullptr, 40.0f, 8.0f, kShrunkSide, kShrunkSide, kWhite, DrawTransform{90.0f, 44.0f, 12.0f});
        renderer->DrawGeometry(texture.Get(), {quad.vertices.data(), quad.vertices.size()}, {quad.indices.data(), quad.indices.size()}, 0.0f, 0.0f);
        renderer->SetViewTransform(ViewTransform{0.125f, 0.0f, 0.0f});  // the size on the output counts, not the size of the call
        renderer->DrawTexture(*texture, nullptr, 832.0f, 64.0f, 64.0f, 64.0f);
        renderer->SetViewTransform({});
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        ExpectPatternAverage(image, 8, 8);
        ExpectPatternAverage(image, 40, 8);
        ExpectPatternAverage(image, 72, 8);
        ExpectPatternAverage(image, 104, 8);
    }

    TEST_F(SDLCaptureTest, ASourceRectIsCutFromTheLevelTheDrawIsMadeFrom) {
        const Array<Color, 4> colors = {kRed, Color{0, 255, 0, 255}, Color{0, 0, 255, 255}, kWhite};
        const IntrusivePtr<ITexture> texture = MakeTexture(MakeLargeQuadrants(colors));
        ASSERT_TRUE(texture);
        const Rect quadrant{32.0f, 32.0f, 32.0f, 32.0f};
        // Less than a texel high on the level its width asks for, so it is drawn from a level where it still holds one
        const Rect strip{0.0f, 36.0f, 64.0f, 4.0f};
        const float v0 = strip.y / kLargeSide;
        const float v1 = (strip.y + strip.h) / kLargeSide;
        const Array<GeometryVertex, 4> vertices{{{72.0f, 8.0f, kWhite, 0.0f, v0}, {80.0f, 8.0f, kWhite, 1.0f, v0}, {80.0f, 9.0f, kWhite, 1.0f, v1}, {72.0f, 9.0f, kWhite, 0.0f, v1}}};
        const Array<int, 6> indices{0, 1, 2, 0, 2, 3};

        renderer->Clear(kBackground);
        renderer->DrawTexture(*texture, &quadrant, 8.0f, 8.0f, 4.0f, 4.0f);
        renderer->DrawTexture(*texture, &strip, 40.0f, 8.0f, 8.0f, 1.0f);
        renderer->DrawGeometry(texture.Get(), {vertices.data(), vertices.size()}, {indices.data(), indices.size()}, 0.0f, 0.0f);
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        EXPECT_TRUE(IsNear(PixelAt(image, 9, 9), AsPixel(colors[3]), kBlendTolerance));
        for (const uint32_t x : {40u, 72u}) {
            EXPECT_TRUE(IsNear(PixelAt(image, x + 1, 8), AsPixel(colors[2]), kBlendTolerance)) << "at " << x;
            EXPECT_TRUE(IsNear(PixelAt(image, x + 6, 8), AsPixel(colors[3]), kBlendTolerance)) << "at " << x;
        }
    }

    TEST_F(SDLCaptureTest, AGeometryDrawTakesEachTriangleFromItsLevelAndKeepsTheOrder) {
        const IntrusivePtr<ITexture> texture = MakeTexture(MakeBlockPattern());
        ASSERT_TRUE(texture);
        Vector<GeometryVertex> vertices;
        Vector<int> indices;
        AppendSquare(vertices, indices, 8.0f, 8.0f, kShrunkSide);
        AppendSquare(vertices, indices, 40.0f, 8.0f, static_cast<float>(kLargeSide));
        AppendSquare(vertices, indices, 40.0f, 8.0f, kShrunkSide);  // over the corner of the large one

        renderer->Clear(kBackground);
        renderer->TakeRenderCounters();
        renderer->DrawGeometry(texture.Get(), {vertices.data(), vertices.size()}, {indices.data(), indices.size()}, 0.0f, 0.0f);
        const RenderCounters counters = renderer->TakeRenderCounters();
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        ExpectPatternAverage(image, 8, 8);
        ExpectPatternAverage(image, 40, 8);
        EXPECT_EQ(PixelAt(image, 40 + 48, 8 + 48), AsPixel(kWhite));
        EXPECT_EQ(PixelAt(image, 40 + 52, 8 + 52), AsPixel(kBlack));
        // One draw to the counters, however many runs of levels SDL got
        EXPECT_EQ(counters.drawCalls, 1u);
        EXPECT_EQ(counters.geometryUploadBytes, vertices.size() * 8 * sizeof(float) + indices.size() * sizeof(int));
    }

    TEST_F(SDLCaptureTest, ABatchOfOneTextureTakesEachQuadFromItsLevel) {
        const IntrusivePtr<ITexture> texture = MakeTexture(MakeBlockPattern());
        ASSERT_TRUE(texture);
        renderer->SetBatchOnlyExactDraws(false);  // as a GPU driver, where textured quads are batched

        renderer->Clear(kBackground);
        renderer->TakeRenderCounters();
        renderer->DrawTexture(*texture, nullptr, 40.0f, 8.0f, static_cast<float>(kLargeSide), static_cast<float>(kLargeSide));
        renderer->DrawTexture(*texture, nullptr, 8.0f, 8.0f, kShrunkSide, kShrunkSide);
        renderer->Flush();
        const RenderCounters counters = renderer->TakeRenderCounters();
        const PixelBuffer image = PresentAndRead();

        ASSERT_FALSE(image.rgba.empty());
        EXPECT_EQ(counters.drawCalls, 1u);
        ExpectPatternAverage(image, 8, 8);
        EXPECT_EQ(PixelAt(image, 40 + 48, 8 + 48), AsPixel(kWhite));
        EXPECT_EQ(PixelAt(image, 40 + 52, 8 + 52), AsPixel(kBlack));
    }

    TEST_F(SDLCaptureTest, AShrunkCheckerOfTransparentTexelsIsNotDarkened) {
        const IntrusivePtr<ITexture> texture = MakeTexture(MakeLargeImage([](uint32_t column, uint32_t row) { return (column + row) % 2 == 0 ? kRed : Color{0, 0, 0, 0}; }));
        ASSERT_TRUE(texture);

        renderer->Clear(Color{0, 0, 255, 255});
        renderer->DrawTexture(*texture, nullptr, 8.0f, 8.0f, kShrunkSide, kShrunkSide);
        const PixelBuffer image = PresentAndRead();

        // Red at half alpha over blue; the black of the transparent texels is no part of it
        EXPECT_TRUE(IsNear(PixelAt(image, 9, 9), {128, 0, 127, 255}, kBlendTolerance));
        EXPECT_TRUE(IsNear(PixelAt(image, 12, 12), {128, 0, 127, 255}, kBlendTolerance));
    }

    TEST_F(SDLCaptureTest, ADrawAtMoreThanHalfSizeIsTheSameAsWithoutAChain) {
        const PixelBuffer pattern = MakeBlockPattern();
        const IntrusivePtr<ITexture> full = MakeTexture(pattern);
        const IntrusivePtr<ITexture> single = MakeTexture(pattern, TextureMips::None());
        ASSERT_TRUE(full);
        ASSERT_TRUE(single);
        const auto draw = [this](ITexture& texture) {
            const Rect part{8.0f, 8.0f, 40.0f, 40.0f};
            const GeometryQuad quad = Quad(200.0f, 8.0f, 240.0f, 48.0f, kWhite);
            renderer->Clear(kBackground);
            renderer->DrawTexture(texture, nullptr, 8.0f, 8.0f, 40.0f, 40.0f);
            renderer->DrawTexture(texture, &part, 60.0f, 8.0f, 24.0f, 24.0f);
            renderer->DrawTransformedTexture(texture, nullptr, 120.0f, 8.0f, 40.0f, 40.0f, kWhite, DrawTransform{30.0f, 140.0f, 28.0f});
            renderer->DrawGeometry(&texture, {quad.vertices.data(), quad.vertices.size()}, {quad.indices.data(), quad.indices.size()}, 0.0f, 0.0f);
            return PresentAndRead();
        };

        const PixelBuffer withChain = draw(*full);
        const PixelBuffer without = draw(*single);

        ASSERT_FALSE(withChain.rgba.empty());
        EXPECT_TRUE(withChain.rgba == without.rgba);
    }

    TEST_F(SDLCaptureTest, ADeviceResetMakesEveryLevelOfAFileTextureAgain) {
        CoreManager::GetRendererManager().SetRenderer(renderer);
        const Path file = TestTempPath("device_reset_levels") / "pattern.png";
        MakeDirectory(file.Parent());
        const ScopedContentMount mount(file.Parent());
        const std::expected<PngImage, String> png = EncodePng(MakeBlockPattern(), 0);
        ASSERT_TRUE(png) << png.error().c_str();
        WriteFile(file, StringView(reinterpret_cast<const char*>(png->bytes.data()), png->bytes.size()));
        ResourceManager& resources = CoreManager::GetResourceManager();
        const ResourceHandle<ITexture> texture = resources.Load<ITexture>(file.CStr());
        ASSERT_TRUE(texture);

        SDLEvents::RenderDeviceResetEvent::Emit(false);

        EXPECT_EQ(texture->GetMipLevelCount(), kLargeLevels);
        renderer->Clear(kBackground);
        renderer->DrawTexture(*texture, nullptr, 8.0f, 8.0f, kShrunkSide, kShrunkSide);
        ExpectPatternAverage(PresentAndRead(), 8, 8);

        resources.Evict(file.CStr());
        CoreManager::GetRendererManager().SetRenderer({});
        RemoveDirectory(file.Parent());
    }

    TEST_F(SDLCaptureTest, AFileTheTextureLibraryOptsOutIsLoadedWithoutAChain) {
        CoreManager::GetRendererManager().SetRenderer(renderer);
        const Path file = TestTempPath("mips_opt_out") / "pattern.png";
        MakeDirectory(file.Parent());
        const ScopedContentMount mount(file.Parent());
        const std::expected<PngImage, String> png = EncodePng(MakeBlockPattern(), 0);
        ASSERT_TRUE(png) << png.error().c_str();
        WriteFile(file, StringView(reinterpret_cast<const char*>(png->bytes.data()), png->bytes.size()));
        SpriteEntry sprite;
        sprite.name = "SDLCaptureOptOut"_intern;
        sprite.texturePath = PoolString::Intern(file.CStr());
        sprite.mipmaps = false;
        ResourceManager& resources = CoreManager::GetResourceManager();
        const ScopeGuard giveBack([&] {
            CoreManager::GetTextureLibrary().Remove(sprite.name);
            resources.Evict(file.CStr());
            CoreManager::GetRendererManager().SetRenderer({});
            RemoveDirectory(file.Parent());
        });
        CoreManager::GetTextureLibrary().AddOrUpdate(sprite);
        const ResourceHandle<ITexture> texture = resources.Load<ITexture>(file.CStr());
        ASSERT_TRUE(texture);

        EXPECT_EQ(texture->GetMipLevelCount(), 1u);
        SDLEvents::RenderDeviceResetEvent::Emit(false);
        EXPECT_EQ(texture->GetMipLevelCount(), 1u);
    }

    namespace {

        /// Frames whose picture the caller says nobody will look at (IRenderer::SetPictureSkipped())
        class SDLSkippedPictureTest : public SDLCaptureTest {
        protected:
            void BeginSkippedFrame() {
                renderer->SetPictureSkipped(true);
                renderer->BeginFrame(kBackground);
            }

            void AskForCapture() {
                renderer->RequestCapture([this](CaptureResult result) { captured = std::move(result); });
            }

            void DrawRedAt(float x) {
                renderer->DrawFilledRect(x, 50.0f, 100.0f, 100.0f, kRed);
            }

            /// The captured pixel at (@p x, 80): inside the rect of DrawRedAt() or on the background beside it
            Pixel CapturedPixel(uint32_t x) const {
                if (!captured || !captured->has_value()) {
                    ADD_FAILURE() << "nothing was captured";
                    return {};
                }
                return PixelAt(**captured, x, 80);
            }

            Optional<CaptureResult> captured;
        };

    }  // namespace

    TEST_F(SDLSkippedPictureTest, ACaptureAskedBeforeTheFirstDrawGetsThatFrame) {
        renderer->BeginFrame(kWhite);  // what a capture of the untouched back buffer would show
        renderer->Present();

        BeginSkippedFrame();
        AskForCapture();
        DrawRedAt(100.0f);
        renderer->Present();

        EXPECT_EQ(CapturedPixel(150), AsPixel(kRed));
        EXPECT_EQ(CapturedPixel(50), AsPixel(kBackground));
    }

    TEST_F(SDLSkippedPictureTest, ACaptureAskedAfterADrawWaitsForTheNextFrame) {
        BeginSkippedFrame();
        DrawRedAt(100.0f);
        renderer->EndFrame();  // a gathered rect is not lost until it is submitted
        AskForCapture();
        renderer->Present();
        EXPECT_FALSE(captured.has_value()) << "the picture of this frame has a hole";

        BeginSkippedFrame();  // as the loop asks for every stepped frame: a pending capture wins
        DrawRedAt(300.0f);
        renderer->Present();

        EXPECT_EQ(CapturedPixel(350), AsPixel(kRed));
        EXPECT_EQ(CapturedPixel(150), AsPixel(kBackground));
    }

    TEST_F(SDLSkippedPictureTest, ARenderTargetIsStillDrawn) {
        const IntrusivePtr<IRenderTarget> target = renderer->CreateRenderTarget(32, 32);
        ASSERT_TRUE(target);

        BeginSkippedFrame();
        renderer->RequestTargetCapture(target, [this](CaptureResult result) { captured = std::move(result); });
        renderer->SetRenderTarget(target.Get());
        renderer->DrawFilledRect(0.0f, 0.0f, 32.0f, 32.0f, kRed);
        renderer->UnsetRenderTarget();
        renderer->Present();

        ASSERT_TRUE(captured.has_value());
        ASSERT_TRUE(captured->has_value()) << captured->error().c_str();
        EXPECT_EQ(PixelAt(**captured, 16, 16), AsPixel(kRed));
    }

    TEST_F(SDLSkippedPictureTest, TheDrawCountersAreThoseOfADrawnFrame) {
        const IntrusivePtr<ITexture> texture = MakeSolidTexture(8, 8, kRed);
        ASSERT_TRUE(texture);
        const GeometryQuad quad = Quad(400.0f, 50.0f, 440.0f, 90.0f, kRed);
        const auto frame = [&](bool skipped) {
            renderer->SetPictureSkipped(skipped);
            renderer->BeginFrame(kBackground);
            DrawRedAt(100.0f);
            renderer->DrawFilledRect(220.5f, 50.0f, 20.0f, 20.0f, kRed);
            renderer->DrawTexture(*texture, nullptr, 250.0f, 50.0f, 32.0f, 32.0f);
            renderer->DrawTransformedTexture(*texture, nullptr, 300.0f, 50.0f, 32.0f, 32.0f, kWhite, DrawTransform{45.0f, 316.0f, 66.0f});
            renderer->PushClipRect({390.0f, 40.0f, 40.0f, 40.0f});
            renderer->DrawGeometry(nullptr, quad.vertices, quad.indices, 0.0f, 0.0f);
            renderer->PopClipRect();
            renderer->Present();
            return renderer->TakeRenderCounters();
        };
        frame(false);  // the first texture switch of a renderer is counted against no texture at all
        const RenderCounters drawn = frame(false);
        const RenderCounters skipped = frame(true);

        EXPECT_GT(drawn.drawCalls, 0u);
        EXPECT_EQ(skipped.drawCalls, drawn.drawCalls);
        EXPECT_EQ(skipped.primitives, drawn.primitives);
        EXPECT_EQ(skipped.triangles, drawn.triangles);
        EXPECT_EQ(skipped.textureSwitches, drawn.textureSwitches);
        EXPECT_EQ(skipped.batchBreaks, drawn.batchBreaks);
        EXPECT_EQ(skipped.geometryUploadBytes, drawn.geometryUploadBytes);
    }

    TEST_F(SDLSkippedPictureTest, TheSkippingEndsWithTheFrame) {
        BeginSkippedFrame();
        renderer->Present();

        renderer->BeginFrame(kBackground);
        DrawRedAt(100.0f);
        renderer->EndFrame();
        AskForCapture();
        renderer->Present();

        EXPECT_EQ(CapturedPixel(150), AsPixel(kRed));
        EXPECT_EQ(CapturedPixel(50), AsPixel(kBackground));
    }

}  // namespace BECore::Tests
