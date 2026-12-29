#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/MachineProbes.h>
#include <CoreSDL/SDLMainWindow.h>
#include <CoreSDL/SDLRenderTarget.h>
#include <CoreSDL/SDLRendererBackend.h>
#include <SDL3/SDL.h>
#include <backends/imgui_impl_sdlrenderer3.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kWindowConfig = "config/SDLWindowConfig.xml";
        constexpr uint32_t kTargetSize = 40;
        constexpr float kShownAtX = 200.0f;  // where a test draws a target onto the back buffer
        constexpr float kShownAtY = 50.0f;
        constexpr float kInside = 20.0f;  // from the corner of the shown target: well inside it

        const Color kBackground{10, 20, 30, 255};
        const Color kRed{255, 0, 0, 255};
        const Color kGreen{0, 255, 0, 255};
        const Color kBlue{0, 0, 255, 255};
        const Color kBlack{0, 0, 0, 255};

        using Pixel = Array<uint8_t, 4>;

        Pixel AsPixel(const Color& color) {
            return {color.r, color.g, color.b, color.a};
        }

        Pixel PixelAt(const PixelBuffer& image, float x, float y) {
            const size_t offset = (static_cast<size_t>(y) * image.width + static_cast<size_t>(x)) * 4;
            if (offset + 4 > image.rgba.size()) {
                ADD_FAILURE() << "no pixel (" << x << ", " << y << ") in an image of " << image.width << " x " << image.height;
                return {};
            }
            return {image.rgba[offset], image.rgba[offset + 1], image.rgba[offset + 2], image.rgba[offset + 3]};
        }

        /// A target that no renderer made
        class ForeignTarget : public IRenderTarget {
        public:
            uint32_t GetWidth() const override {
                return kTargetSize;
            }
            uint32_t GetHeight() const override {
                return kTargetSize;
            }
            ColorFormat GetColorFormat() const override {
                return ColorFormat::Output;
            }
            void* GetImGuiTextureId() const override {
                return nullptr;
            }
        };

        /// A headless window with the SDL renderer on it; a machine without the dummy video driver skips the test
        class SDLRenderTargetTest : public ::testing::Test {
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

            /// Draws the target onto the back buffer at (@p x, @p y) with SDL itself, so the test reads what the target holds
            void Show(const IntrusivePtr<IRenderTarget>& target, float x, float y) {
                auto* sdlTarget = dynamic_cast<SDLRenderTarget*>(target.Get());
                ASSERT_NE(sdlTarget, nullptr);
                const SDL_FRect destination{x, y, static_cast<float>(target->GetWidth()), static_cast<float>(target->GetHeight())};
                SDL_RenderTexture(renderer->GetSDLRenderer(), sdlTarget->GetSDLTexture(), nullptr, &destination);
            }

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

            /// A target of 64 by 32 filled with @p color by a draw of this frame
            IntrusivePtr<IRenderTarget> MakeFilledTarget(const Color& color) {
                auto target = renderer->CreateRenderTarget(64, 32);
                if (!target) {
                    ADD_FAILURE() << "no render target: " << SDL_GetError();
                    return {};
                }
                renderer->SetRenderTarget(target.Get());
                renderer->DrawFilledRect(0.0f, 0.0f, 64.0f, 32.0f, color);
                renderer->UnsetRenderTarget();
                return target;
            }

            IntrusivePtr<SDLMainWindow> window;
            IntrusivePtr<SDLRendererBackend> renderer;
        };

    }  // namespace

    TEST_F(SDLRenderTargetTest, AnImGuiFrameOfAHighDensityWindowIsDrawnAtItsFramebufferScale) {
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.DisplaySize = ImVec2(100.0f, 100.0f);
        io.DisplayFramebufferScale = ImVec2(2.0f, 2.0f);
        ASSERT_TRUE(ImGui_ImplSDLRenderer3_Init(renderer->GetSDLRenderer()));
        ImGui::NewFrame();
        ImGui::GetForegroundDrawList()->AddRectFilled(ImVec2(20.0f, 20.0f), ImVec2(40.0f, 40.0f), IM_COL32(255, 0, 0, 255));
        ImGui::Render();

        renderer->Clear(kBackground);
        renderer->DrawImGui(*ImGui::GetDrawData());
        const PixelBuffer image = PresentAndRead();
        ImGui_ImplSDLRenderer3_Shutdown();
        ImGui::DestroyContext();

        EXPECT_EQ(PixelAt(image, 60.0f, 60.0f), AsPixel(kRed)) << "inside the rect at twice its window units";
        EXPECT_EQ(PixelAt(image, 30.0f, 30.0f), AsPixel(kBackground)) << "the rect was drawn in window units";
        float scaleX = 0.0f;
        float scaleY = 0.0f;
        SDL_GetRenderScale(renderer->GetSDLRenderer(), &scaleX, &scaleY);
        EXPECT_EQ(scaleX, 1.0f) << "the engine's own draws are in output pixels";
    }

    TEST_F(SDLRenderTargetTest, TargetHasItsSizeAndATextureId) {
        const auto target = renderer->CreateRenderTarget(64, 32);
        ASSERT_TRUE(target);
        EXPECT_EQ(target->GetWidth(), 64u);
        EXPECT_EQ(target->GetHeight(), 32u);
        EXPECT_NE(target->GetImGuiTextureId(), nullptr);
    }

    TEST_F(SDLRenderTargetTest, ZeroSideGivesNoTarget) {
        EXPECT_FALSE(renderer->CreateRenderTarget(0, 32));
        EXPECT_FALSE(renderer->CreateRenderTarget(64, 0));
    }

    TEST_F(SDLRenderTargetTest, DrawsBetweenSetAndUnsetGoIntoTheTargetOnly) {
        const auto target = renderer->CreateRenderTarget(kTargetSize, kTargetSize);
        ASSERT_TRUE(target);

        renderer->Clear(kBackground);
        renderer->SetRenderTarget(target.Get());
        renderer->DrawFilledRect(0.0f, 0.0f, static_cast<float>(kTargetSize), static_cast<float>(kTargetSize), kRed);
        renderer->UnsetRenderTarget();
        Show(target, kShownAtX, kShownAtY);
        const PixelBuffer image = PresentAndRead();

        EXPECT_EQ(PixelAt(image, kInside, kInside), AsPixel(kBackground)) << "the rect drawn into the target reached the back buffer";
        EXPECT_EQ(PixelAt(image, kShownAtX + kInside, kShownAtY + kInside), AsPixel(kRed));
    }

    TEST_F(SDLRenderTargetTest, ClearBeforeSetColoursTheTargetAndTheNextPassStartsBlack) {
        const auto first = renderer->CreateRenderTarget(kTargetSize, kTargetSize);
        const auto second = renderer->CreateRenderTarget(kTargetSize, kTargetSize);
        ASSERT_TRUE(first);
        ASSERT_TRUE(second);

        renderer->Clear(kGreen);
        renderer->SetRenderTarget(first.Get());
        renderer->UnsetRenderTarget();
        renderer->SetRenderTarget(second.Get());  // no Clear() named a colour for this pass since the last one: opaque black
        renderer->UnsetRenderTarget();
        renderer->Clear(kBackground);
        Show(first, kShownAtX, kShownAtY);
        Show(second, kShownAtX + 100.0f, kShownAtY);
        const PixelBuffer image = PresentAndRead();

        EXPECT_EQ(PixelAt(image, kShownAtX + kInside, kShownAtY + kInside), AsPixel(kGreen));
        EXPECT_EQ(PixelAt(image, kShownAtX + 100.0f + kInside, kShownAtY + kInside), AsPixel(kBlack));
        EXPECT_EQ(PixelAt(image, kInside, kInside), AsPixel(kBackground)) << "the back buffer keeps the colour of its own Clear()";
    }

    TEST_F(SDLRenderTargetTest, BeginFrameFillsTheWholeBackBuffer) {
        renderer->BeginFrame(kGreen);
        const PixelBuffer image = PresentAndRead();

        EXPECT_EQ(PixelAt(image, kInside, kInside), AsPixel(kGreen));
        EXPECT_EQ(PixelAt(image, static_cast<float>(image.width - 1), static_cast<float>(image.height - 1)), AsPixel(kGreen));
    }

    TEST_F(SDLRenderTargetTest, InsideAFrameClearOnlyNamesTheColourOfTheNextTarget) {
        const auto target = renderer->CreateRenderTarget(kTargetSize, kTargetSize);
        ASSERT_TRUE(target);

        renderer->BeginFrame(kGreen);
        renderer->Clear(kBackground);
        renderer->SetRenderTarget(target.Get());
        renderer->UnsetRenderTarget();
        Show(target, kShownAtX, kShownAtY);
        const PixelBuffer image = PresentAndRead();

        EXPECT_EQ(PixelAt(image, kInside, kInside), AsPixel(kGreen)) << "the Clear() of the target covered the frame colour";
        EXPECT_EQ(PixelAt(image, kShownAtX + kInside, kShownAtY + kInside), AsPixel(kBackground));
    }

    TEST_F(SDLRenderTargetTest, ClearFillsTheBackBufferAgainOnceTheFrameIsPresented) {
        renderer->BeginFrame(kGreen);
        renderer->Present();

        renderer->Clear(kRed);
        const PixelBuffer image = PresentAndRead();

        EXPECT_EQ(PixelAt(image, kInside, kInside), AsPixel(kRed));
    }

    TEST_F(SDLRenderTargetTest, OutputSizeIsTheTargetsBetweenSetAndUnset) {
        const auto target = renderer->CreateRenderTarget(64, 32);
        ASSERT_TRUE(target);
        const float windowWidth = renderer->GetOutputWidth();
        const float windowHeight = renderer->GetOutputHeight();
        ASSERT_GT(windowWidth, 64.0f);

        renderer->SetRenderTarget(target.Get());
        EXPECT_EQ(renderer->GetOutputWidth(), 64.0f);
        EXPECT_EQ(renderer->GetOutputHeight(), 32.0f);
        renderer->UnsetRenderTarget();
        EXPECT_EQ(renderer->GetOutputWidth(), windowWidth);
        EXPECT_EQ(renderer->GetOutputHeight(), windowHeight);
    }

    TEST_F(SDLRenderTargetTest, ATargetReleasedBeforeOrAfterTheRendererIsDestroyedIsSafe) {
        auto released = renderer->CreateRenderTarget(kTargetSize, kTargetSize);
        auto kept = renderer->CreateRenderTarget(kTargetSize, kTargetSize);
        ASSERT_TRUE(released && kept);
        renderer->SetRenderTarget(kept.Get());
        released.Reset();  // the renderer forgets this one and no other

        renderer->Destroy();
        renderer->SetRenderTarget(kept.Get());  // its texture is gone with the renderer

        EXPECT_EQ(kept->GetImGuiTextureId(), nullptr);
        EXPECT_EQ(kept->GetWidth(), kTargetSize);
        kept.Reset();  // would destroy the texture a second time without the release in Destroy()
    }

    TEST_F(SDLRenderTargetTest, TargetDestroyedWhileCurrentLeavesTheBackBufferDrawable) {
        auto target = renderer->CreateRenderTarget(kTargetSize, kTargetSize);
        ASSERT_TRUE(target);
        renderer->Clear(kBackground);
        renderer->SetRenderTarget(target.Get());
        target.Reset();

        renderer->DrawFilledRect(kInside, kInside, 10.0f, 10.0f, kRed);
        const PixelBuffer image = PresentAndRead();

        EXPECT_EQ(PixelAt(image, kInside + 5.0f, kInside + 5.0f), AsPixel(kRed));
    }

    TEST_F(SDLRenderTargetTest, AForeignTargetKeepsTheBackBufferAndNoTargetReturnsToIt) {
        const auto target = renderer->CreateRenderTarget(kTargetSize, kTargetSize);
        ASSERT_TRUE(target);
        renderer->Clear(kBackground);
        const float windowWidth = renderer->GetOutputWidth();
        const LogRecorder log;

        renderer->SetRenderTarget(New<ForeignTarget>().Get());
        EXPECT_EQ(renderer->GetOutputWidth(), windowWidth);
        renderer->DrawFilledRect(0.0f, 0.0f, static_cast<float>(kTargetSize), static_cast<float>(kTargetSize), kRed);
        renderer->SetRenderTarget(target.Get());
        renderer->SetRenderTarget(nullptr);
        EXPECT_EQ(renderer->GetOutputWidth(), windowWidth);
        const PixelBuffer image = PresentAndRead();

        EXPECT_EQ(PixelAt(image, kInside, kInside), AsPixel(kRed)) << "the draw after the refused target went elsewhere";
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"not a live target"}), 1u);
    }

    TEST_F(SDLRenderTargetTest, TwoTargetsDrawIndependentlyAndAResizeIsANewTarget) {
        auto first = renderer->CreateRenderTarget(kTargetSize, kTargetSize);
        const auto second = renderer->CreateRenderTarget(kTargetSize * 2, kTargetSize);
        ASSERT_TRUE(first);
        ASSERT_TRUE(second);

        renderer->SetRenderTarget(first.Get());
        renderer->DrawFilledRect(0.0f, 0.0f, static_cast<float>(kTargetSize), static_cast<float>(kTargetSize), kRed);
        renderer->SetRenderTarget(second.Get());
        renderer->DrawFilledRect(0.0f, 0.0f, static_cast<float>(kTargetSize * 2), static_cast<float>(kTargetSize), kBlue);
        renderer->UnsetRenderTarget();

        first = renderer->CreateRenderTarget(kTargetSize / 2, kTargetSize / 2);  // the viewport's resize: the old target goes, a new one comes
        ASSERT_TRUE(first);
        renderer->SetRenderTarget(first.Get());
        renderer->DrawFilledRect(0.0f, 0.0f, static_cast<float>(kTargetSize), static_cast<float>(kTargetSize), kGreen);
        renderer->UnsetRenderTarget();

        renderer->Clear(kBackground);
        Show(first, kShownAtX, kShownAtY);
        Show(second, kShownAtX + 100.0f, kShownAtY);
        const PixelBuffer image = PresentAndRead();

        EXPECT_EQ(PixelAt(image, kShownAtX + 10.0f, kShownAtY + 10.0f), AsPixel(kGreen));
        EXPECT_EQ(PixelAt(image, kShownAtX + 100.0f + 10.0f, kShownAtY + 10.0f), AsPixel(kBlue));
        EXPECT_EQ(PixelAt(image, kShownAtX + 100.0f + 70.0f, kShownAtY + 10.0f), AsPixel(kBlue)) << "the wider target keeps its whole width";
    }

    TEST_F(SDLRenderTargetTest, ATargetCaptureIsTheTargetAsTheFrameLeavesItAtItsOwnSize) {
        const auto target = renderer->CreateRenderTarget(64, 32);
        ASSERT_TRUE(target);
        const Color translucent{40, 80, 120, 128};
        Optional<CaptureResult> captured;

        renderer->BeginFrame(kGreen);
        renderer->RequestTargetCapture(target, [&captured](CaptureResult result) { captured = std::move(result); });
        renderer->Clear(translucent);
        renderer->SetRenderTarget(target.Get());
        renderer->DrawFilledRect(0.0f, 0.0f, 16.0f, 16.0f, kRed);  // after the request: the picture is the one at the present
        EXPECT_FALSE(captured.has_value());
        renderer->Present();  // the pass is still open

        ASSERT_TRUE(captured.has_value());
        ASSERT_TRUE(captured->has_value()) << captured->error().c_str();
        const PixelBuffer& image = **captured;
        EXPECT_EQ(image.width, 64u);
        EXPECT_EQ(image.height, 32u);
        EXPECT_EQ(image.rgba.size(), 64u * 32u * 4u);
        EXPECT_EQ(PixelAt(image, 8.0f, 8.0f), AsPixel(kRed));
        EXPECT_EQ(PixelAt(image, 40.0f, 24.0f), AsPixel(translucent)) << "the alpha is the one the target holds";
    }

    TEST_F(SDLRenderTargetTest, ATargetCaptureLeavesTheBackBufferBoundAndAsDrawn) {
        renderer->BeginFrame(kGreen);
        const auto target = MakeFilledTarget(kRed);
        const float windowWidth = renderer->GetOutputWidth();
        Optional<Pixel> backBuffer;
        float widthAtAnswer = 0.0f;

        // The answer comes before the present, so the back buffer can still be read from it
        renderer->RequestTargetCapture(target, [this, &backBuffer, &widthAtAnswer](CaptureResult result) {
            EXPECT_TRUE(result.has_value());
            widthAtAnswer = renderer->GetOutputWidth();
            const SDL_Rect corner{0, 0, 1, 1};
            if (SDL_Surface* surface = SDL_RenderReadPixels(renderer->GetSDLRenderer(), &corner)) {
                Pixel pixel{};
                SDL_ReadSurfacePixel(surface, 0, 0, &pixel[0], &pixel[1], &pixel[2], &pixel[3]);
                SDL_DestroySurface(surface);
                backBuffer = pixel;
            }
        });
        renderer->Present();

        EXPECT_EQ(widthAtAnswer, windowWidth);
        ASSERT_TRUE(backBuffer.has_value());
        EXPECT_EQ(*backBuffer, AsPixel(kGreen));
    }

    TEST_F(SDLRenderTargetTest, ATargetRequestAndABackBufferRequestReplaceEachOther) {
        renderer->BeginFrame(kGreen);
        const auto target = MakeFilledTarget(kRed);
        Optional<CaptureResult> first;
        Optional<CaptureResult> second;
        Optional<CaptureResult> third;

        renderer->RequestTargetCapture(target, [&first](CaptureResult result) { first = std::move(result); });
        renderer->RequestCapture([&second](CaptureResult result) { second = std::move(result); });
        ASSERT_TRUE(first.has_value());
        EXPECT_FALSE(first->has_value());
        renderer->Present();
        ASSERT_TRUE(second.has_value());
        ASSERT_TRUE(second->has_value());
        EXPECT_GT((*second)->width, 64u) << "the window, not the target of the replaced request";

        renderer->BeginFrame(kGreen);
        second.reset();
        renderer->RequestCapture([&second](CaptureResult result) { second = std::move(result); });
        renderer->RequestTargetCapture(target, [&third](CaptureResult result) { third = std::move(result); });
        ASSERT_TRUE(second.has_value());
        EXPECT_FALSE(second->has_value());
        renderer->Present();
        ASSERT_TRUE(third.has_value());
        ASSERT_TRUE(third->has_value());
        EXPECT_EQ((*third)->width, 64u);
    }

    TEST_F(SDLRenderTargetTest, APendingTargetCaptureKeepsTheTargetAlive) {
        renderer->BeginFrame(kGreen);
        auto target = MakeFilledTarget(kRed);
        Optional<CaptureResult> captured;

        renderer->RequestTargetCapture(target, [&captured](CaptureResult result) { captured = std::move(result); });
        target.Reset();
        renderer->Present();

        ASSERT_TRUE(captured.has_value());
        ASSERT_TRUE(captured->has_value()) << captured->error().c_str();
        EXPECT_EQ(PixelAt(**captured, 8.0f, 8.0f), AsPixel(kRed));
    }

    TEST_F(SDLRenderTargetTest, ACaptureOfNoTargetOfThisRendererIsAnError) {
        const auto released = MakeFilledTarget(kRed);
        int errors = 0;
        const auto count = [&errors](CaptureResult result) { errors += result.has_value() ? 0 : 1; };

        renderer->RequestTargetCapture({}, count);
        renderer->RequestTargetCapture(New<ForeignTarget>(), count);
        renderer->Destroy();
        renderer->RequestTargetCapture(released, count);

        EXPECT_EQ(errors, 3);
    }

    TEST_F(SDLRenderTargetTest, DestroyDropsAPendingTargetCapture) {
        auto target = MakeFilledTarget(kRed);
        int calls = 0;
        renderer->RequestTargetCapture(target, [&calls](CaptureResult) { ++calls; });

        renderer->Destroy();

        EXPECT_EQ(calls, 0);
        EXPECT_EQ(target->GetImGuiTextureId(), nullptr);
    }

}  // namespace BECore::Tests
