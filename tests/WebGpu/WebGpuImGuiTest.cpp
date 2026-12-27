#include <BECore/RefCounted/New.h>
#include <CoreSDL/SDLMainWindow.h>
#include <Events/RenderEvents.h>
#include <SDL3/SDL_video.h>
#include <WebGpu/WebGpuTestSupport.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr int kWindowWidth = 160;
        constexpr int kWindowHeight = 128;
        constexpr uint32_t kTargetSide = 16;
        const Color kBackground{0, 0, 0, 255};
        // Dark and middle values: a vertex colour not made linear for the sRGB target comes out lighter
        const Color kRect{40, 90, 200, 255};
        const Color kTargetTop{200, 60, 20, 255};
        const Color kTargetBottom{20, 120, 60, 255};
        const Color kPatchLeft{255, 255, 0, 255};
        const Color kPatchRight{0, 255, 255, 255};

        ImU32 ToImColor(const Color& color) {
            return IM_COL32(color.r, color.g, color.b, color.a);
        }

        ImTextureID ToTextureId(void* handle) {
            return static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(handle));
        }

        // A window, the backend in it and an ImGui context, wired by the events the application's ImGui widget emits
        class WebGpuImGuiTest : public ::testing::Test {
        protected:
            void SetUp() override {
                EngineEnvironment::EnsureCoreServices();
                _errorsBefore = GetWebGpuPageErrorCount();
                ASSERT_TRUE(_window.Initialize("config/SDLWindowConfig.xml"));
                _backend = New<WebGpuRendererBackend>();
                ASSERT_TRUE(_backend->Initialize(_window));
                ASSERT_TRUE(SDL_SetWindowSize(_window.GetSDLWindow(), kWindowWidth, kWindowHeight));
                ImGui::CreateContext();
                ImGui::GetIO().IniFilename = nullptr;
                RenderEvents::ImGuiInitEvent::Emit();
            }

            void TearDown() override {
                RenderEvents::ImGuiShutdownEvent::Emit();
                EXPECT_FALSE(ImGui::GetIO().BackendPlatformUserData);
                ImGui::DestroyContext();
                ExpectNoWebGpuErrorSince(*_backend, _errorsBefore);
                _backend->Destroy();
                _window.Destroy();
            }

            // The captured pixels of a frame whose ImGui part @p draw makes into the background draw list, after @p engineDraws
            PixelBuffer Frame(FunctionRef<void(ImDrawList& list)> draw, FunctionRef<void()> engineDraws = [] {}) {
                return CaptureFrame(*_backend, kBackground, [&] {
                    engineDraws();
                    RenderEvents::ImGuiNewFrameEvent::Emit();
                    ImGui::NewFrame();
                    draw(*ImGui::GetBackgroundDrawList());
                    ImGui::Render();
                    RenderEvents::ImGuiRenderEvent::Emit();
                });
            }

            SDLMainWindow _window;
            IntrusivePtr<WebGpuRendererBackend> _backend;
            int _errorsBefore = 0;
        };

        // Pixels of the rect that differ from the background
        uint32_t CountDrawn(const PixelBuffer& image, uint32_t x, uint32_t y, uint32_t width, uint32_t height) {
            uint32_t drawn = 0;
            for (uint32_t row = y; row < y + height; ++row) {
                for (uint32_t column = x; column < x + width; ++column) {
                    drawn += image.rgba[(size_t{row} * image.width + column) * kPixelChannels] > 128 ? 1 : 0;
                }
            }
            return drawn;
        }

    }  // namespace

    TEST_F(WebGpuImGuiTest, ARectTextAndARenderTargetShowInTheirColoursAndPlaces) {
        const IntrusivePtr<IRenderTarget> target = _backend->CreateRenderTarget(kTargetSide, kTargetSide);
        ASSERT_TRUE(target);

        const PixelBuffer image = Frame(
            [&](ImDrawList& list) {
                list.AddRectFilled(ImVec2(8.0f, 8.0f), ImVec2(40.0f, 40.0f), ToImColor(kRect));
                list.AddImage(ToTextureId(target->GetImGuiTextureId()), ImVec2(48.0f, 8.0f), ImVec2(80.0f, 40.0f));
                list.AddText(nullptr, 32.0f, ImVec2(8.0f, 48.0f), IM_COL32_WHITE, "MMMM");
                // Clipped to its upper half: the scissor counts from the top, as ImGui does
                list.PushClipRect(ImVec2(96.0f, 8.0f), ImVec2(128.0f, 24.0f));
                list.AddRectFilled(ImVec2(96.0f, 8.0f), ImVec2(128.0f, 40.0f), ToImColor(kRect));
                list.PopClipRect();
            },
            [&] {
                _backend->Clear(kTargetBottom);
                _backend->SetRenderTarget(target.Get());
                _backend->DrawFilledRect(0.0f, 0.0f, kTargetSide, kTargetSide / 2.0f, kTargetTop);
                _backend->UnsetRenderTarget();
            });

        ExpectPixel(image, 24, 24, kRect);
        ExpectPixel(image, 4, 4, kBackground);
        ExpectPixel(image, 64, 12, kTargetTop);
        ExpectPixel(image, 64, 36, kTargetBottom);
        ExpectPixel(image, 112, 16, kRect);
        ExpectPixel(image, 112, 32, kBackground);
        // Glyphs: some of the text's box is lit and some is not
        const uint32_t lit = CountDrawn(image, 8, 48, 64, 32);
        EXPECT_GT(lit, 100u);
        EXPECT_LT(lit, 64u * 32u * 3u / 4u);
    }

    // A submit that names a destroyed texture fails whole, so a texture released after it went into the draw list must not be drawn
    TEST_F(WebGpuImGuiTest, AnEngineTextureShowsAndOneReleasedBeforeTheRenderDrawsNothing) {
        const Array<uint8_t, kPixelChannels> texel{kTargetTop.r, kTargetTop.g, kTargetTop.b, kTargetTop.a};
        const IntrusivePtr<ITexture> kept = _backend->CreateTexture(texel.data(), 1, 1);
        IntrusivePtr<ITexture> released = _backend->CreateTexture(texel.data(), 1, 1);
        ASSERT_TRUE(kept);
        ASSERT_TRUE(released);

        const PixelBuffer image = Frame([&](ImDrawList& list) {
            list.AddImage(ToTextureId(released->GetNativeHandle()), ImVec2(48.0f, 8.0f), ImVec2(80.0f, 40.0f));
            list.AddImage(ToTextureId(kept->GetNativeHandle()), ImVec2(8.0f, 8.0f), ImVec2(40.0f, 40.0f));
            released = {};
        });

        ExpectPixel(image, 24, 24, kTargetTop);
        ExpectPixel(image, 64, 24, kBackground);
    }

    // A rect added to the atlas after its texture was made is uploaded by itself, from rows as long as the whole atlas
    TEST_F(WebGpuImGuiTest, APartOfATextureUpdatedLaterShows) {
        Frame([](ImDrawList& list) { list.AddText(ImVec2(8.0f, 8.0f), IM_COL32_WHITE, "a"); });

        ImFontAtlas& atlas = *ImGui::GetIO().Fonts;
        constexpr int kPatchSide = 8;
        ImFontAtlasRect patch;
        ASSERT_NE(atlas.AddCustomRect(kPatchSide, kPatchSide, &patch), ImFontAtlasRectId_Invalid);
        for (int y = 0; y < kPatchSide; ++y) {
            for (int x = 0; x < kPatchSide; ++x) {
                *static_cast<ImU32*>(atlas.TexData->GetPixelsAt(patch.x + x, patch.y + y)) = ToImColor(x < kPatchSide / 2 ? kPatchLeft : kPatchRight);
            }
        }

        const PixelBuffer image = Frame([&](ImDrawList& list) { list.AddImage(atlas.TexRef, ImVec2(16.0f, 16.0f), ImVec2(80.0f, 80.0f), patch.uv0, patch.uv1); });

        ExpectPixel(image, 32, 24, kPatchLeft);
        ExpectPixel(image, 32, 72, kPatchLeft);
        ExpectPixel(image, 64, 24, kPatchRight);
        ExpectPixel(image, 64, 72, kPatchRight);
    }

    // Past 16 bits of vertices ImGui starts a command with a vertex offset
    TEST_F(WebGpuImGuiTest, ADrawListLongerThanItsIndicesReachDrawsItsLastRect) {
        constexpr int kRects = 20000;
        const PixelBuffer image = Frame([](ImDrawList& list) {
            for (int i = 0; i < kRects; ++i) {
                list.AddRectFilled(ImVec2(8.0f, 8.0f), ImVec2(16.0f, 16.0f), ToImColor(kRect));
            }
            list.AddRectFilled(ImVec2(32.0f, 32.0f), ImVec2(48.0f, 48.0f), ToImColor(kTargetTop));
            EXPECT_GT(list.CmdBuffer.Size, 1);
        });

        ExpectPixel(image, 12, 12, kRect);
        ExpectPixel(image, 40, 40, kTargetTop);
    }

}  // namespace BECore::Tests
