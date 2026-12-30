#include <BECore/Renderer/IRenderTarget.h>
#include <Common/GpuPageCases/GpuPageTestBackend.h>
#include <Common/GpuPageCases/ImGuiFrames.h>

// The draw lists of ImGui through the backend of a page

namespace BECore::Tests {

    using namespace ImGuiCases;

    namespace {

        constexpr uint32_t kTargetSide = 16;
        // Dark and middle values: a vertex colour not made linear for the sRGB target comes out lighter
        const Color kRect{40, 90, 200, 255};
        const Color kTargetBottom{20, 120, 60, 255};
        const Color kPatchLeft{255, 255, 0, 255};
        const Color kPatchRight{0, 255, 255, 255};

        ImU32 ToImColor(const Color& color) {
            return IM_COL32(color.r, color.g, color.b, color.a);
        }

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

    TEST(BE_GPU_SUITE(ImGuiTest), ARectTextAndARenderTargetShowInTheirColoursAndPlaces) {
        GpuBackend::WithWindowBackend(kWindowWidth, kWindowHeight, [](IRenderer& renderer) {
            const ScopedImGui imgui;
            const IntrusivePtr<IRenderTarget> target = renderer.CreateRenderTarget(kTargetSide, kTargetSide);
            ASSERT_TRUE(target);

            const PixelBuffer image = CaptureImGuiFrame(
                renderer,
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
                    renderer.Clear(kTargetBottom);
                    renderer.SetRenderTarget(target.Get());
                    renderer.DrawFilledRect(0.0f, 0.0f, kTargetSide, kTargetSide / 2.0f, kTargetTop);
                    renderer.UnsetRenderTarget();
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
        });
    }

    // A display of half the window's size at a framebuffer scale of 2, so that a clip can end between two pixels
    TEST(BE_GPU_SUITE(ImGuiTest), AClipBetweenPixelsOrPartlyOutsideTheTargetKeepsEveryPixelItTouches) {
        GpuBackend::WithWindowBackend(kWindowWidth, kWindowHeight, [](IRenderer& renderer) {
            const ScopedImGui imgui;
            const ImVec2 display(kWindowWidth / 2.0f, kWindowHeight / 2.0f);
            const auto fill = [&](ImDrawList& list, ImVec2 clipMin, ImVec2 clipMax) {
                list.PushClipRect(clipMin, clipMax);
                list.AddRectFilled(ImVec2(-8.0f, -8.0f), ImVec2(display.x + 8.0f, display.y + 8.0f), ToImColor(kRect));
                list.PopClipRect();
            };
            const PixelBuffer image = CaptureImGuiFrame(
                renderer,
                [&](ImDrawList& list) {
                    // Pixels 1.5 to 4.5 in both axes
                    fill(list, ImVec2(0.75f, 0.75f), ImVec2(2.25f, 2.25f));
                    // Past the right and the bottom edge
                    fill(list, ImVec2(display.x - 4.0f, display.y - 4.0f), ImVec2(display.x + 4.0f, display.y + 4.0f));
                    // Past the left edge
                    fill(list, ImVec2(-4.0f, 16.0f), ImVec2(4.0f, 24.0f));
                },
                [] {},
                [&](ImDrawData& drawData) {
                    drawData.DisplaySize = display;
                    drawData.FramebufferScale = ImVec2(2.0f, 2.0f);
                });

            ExpectPixel(image, 1, 1, kRect);
            ExpectPixel(image, 4, 4, kRect);
            ExpectPixel(image, 0, 0, kBackground);
            ExpectPixel(image, 5, 5, kBackground);
            ExpectPixel(image, kWindowWidth - 1, kWindowHeight - 1, kRect);
            ExpectPixel(image, kWindowWidth - 9, kWindowHeight - 9, kBackground);
            ExpectPixel(image, 0, 40, kRect);
            ExpectPixel(image, 9, 40, kBackground);
        });
    }

    // A rect added to the atlas after its texture was made is uploaded by itself, from rows as long as the whole atlas
    TEST(BE_GPU_SUITE(ImGuiTest), APartOfATextureUpdatedLaterShows) {
        GpuBackend::WithWindowBackend(kWindowWidth, kWindowHeight, [](IRenderer& renderer) {
            const ScopedImGui imgui;
            CaptureImGuiFrame(renderer, [](ImDrawList& list) { list.AddText(ImVec2(8.0f, 8.0f), IM_COL32_WHITE, "a"); });

            ImFontAtlas& atlas = *ImGui::GetIO().Fonts;
            constexpr int kPatchSide = 8;
            ImFontAtlasRect patch;
            ASSERT_NE(atlas.AddCustomRect(kPatchSide, kPatchSide, &patch), ImFontAtlasRectId_Invalid);
            for (int y = 0; y < kPatchSide; ++y) {
                for (int x = 0; x < kPatchSide; ++x) {
                    *static_cast<ImU32*>(atlas.TexData->GetPixelsAt(patch.x + x, patch.y + y)) = ToImColor(x < kPatchSide / 2 ? kPatchLeft : kPatchRight);
                }
            }

            const PixelBuffer image = CaptureImGuiFrame(renderer, [&](ImDrawList& list) { list.AddImage(atlas.TexRef, ImVec2(16.0f, 16.0f), ImVec2(80.0f, 80.0f), patch.uv0, patch.uv1); });

            ExpectPixel(image, 32, 24, kPatchLeft);
            ExpectPixel(image, 32, 72, kPatchLeft);
            ExpectPixel(image, 64, 24, kPatchRight);
            ExpectPixel(image, 64, 72, kPatchRight);
        });
    }

    // Past 16 bits of vertices ImGui starts a command with a vertex offset, which GL ES 3.0 has no draw argument for
    TEST(BE_GPU_SUITE(ImGuiTest), ADrawListLongerThanItsIndicesReachDrawsItsLastRect) {
        GpuBackend::WithWindowBackend(kWindowWidth, kWindowHeight, [](IRenderer& renderer) {
            const ScopedImGui imgui;
            constexpr int kRects = 20000;
            const PixelBuffer image = CaptureImGuiFrame(renderer, [](ImDrawList& list) {
                for (int i = 0; i < kRects; ++i) {
                    list.AddRectFilled(ImVec2(8.0f, 8.0f), ImVec2(16.0f, 16.0f), ToImColor(kRect));
                }
                list.AddRectFilled(ImVec2(32.0f, 32.0f), ImVec2(48.0f, 48.0f), ToImColor(kTargetTop));
                EXPECT_GT(list.CmdBuffer.Size, 1);
            });

            ExpectPixel(image, 12, 12, kRect);
            ExpectPixel(image, 40, 40, kTargetTop);
        });
    }

    // The widget that showed the target is gone with the UI, so its request is answered instead of waiting for good
    TEST(BE_GPU_SUITE(ImGuiTest), APendingTargetCaptureIsAnsweredWithAnErrorWhenImGuiShutsDown) {
        GpuBackend::WithWindowBackend(kWindowWidth, kWindowHeight, [](IRenderer& renderer) {
            const IntrusivePtr<IRenderTarget> target = renderer.CreateRenderTarget(kTargetSide, kTargetSide);
            ASSERT_TRUE(target);
            Optional<CaptureResult> answer;
            {
                const ScopedImGui imgui;
                renderer.RequestTargetCapture(target, [&answer](CaptureResult result) { answer = std::move(result); });
                EXPECT_FALSE(answer.has_value());
            }
            EXPECT_TRUE(answer.has_value() && !answer->has_value());
            // The callback must not outlive `answer`
            renderer.RequestCapture({});
        });
    }

}  // namespace BECore::Tests
