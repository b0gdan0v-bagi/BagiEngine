#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <cfloat>
#include <cmath>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{320.0f, 240.0f};
        /// How far the two margins of an axis may differ, in ImGui units
        constexpr float kMaxMarginDifference = 1.0f;
        /// A texel this opaque counts as ink; fainter ones are the fringe of the antialiasing
        constexpr uint8_t kVisibleAlpha = 64;

        /// The margins of the ink inside the button: left and top, right and bottom
        struct Margins {
            ImVec2 before;
            ImVec2 after;
        };

        /// The fonts and the theme of the editor in a context with no backend
        class IconButtonTest : public ::testing::TestWithParam<std::tuple<float, ImGuiSizeProfile>> {  //-NoStd: what gtest's Combine yields
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                const auto [density, profile] = GetParam();
                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = kDisplaySize;
                io.DisplayFramebufferScale = ImVec2(density, density);
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
                fonts = LoadImGuiFonts(io, buffers);
                ApplyImGuiTheme(ImGui::GetStyle(), 1.0f, profile);
                ImGui::GetStyle().FontScaleDpi = GetImGuiFontFactor(profile);
            }

            void TearDown() override {
                // The context goes first: its atlas reads the buffers
                ImGui::DestroyContext();
                SetActiveImGuiFonts({});
            }

            struct Box {
                ImVec2 min{FLT_MAX, FLT_MAX};
                ImVec2 max{-FLT_MAX, -FLT_MAX};

                void Add(const ImVec2& point) {
                    min = ImVec2(eastl::min(min.x, point.x), eastl::min(min.y, point.y));
                    max = ImVec2(eastl::max(max.x, point.x), eastl::max(max.y, point.y));
                }
            };

            /// Draws one IconButton and measures where the visible pixels of its glyph lie inside it. The quad of a glyph says nothing: lucide.ttf
            /// states a glyph box from the origin, so the quad has empty texels on the left and below
            Margins MeasureInk(const char* icon) {
                Box button;
                Box quad;
                Box uv;
                // The first frame bakes the glyph, so the atlas holds still in the measured one
                for (int frame = 0; frame < 2; ++frame) {
                    quad = Box();
                    uv = Box();
                    ImGui::NewFrame();
                    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
                    ImGui::SetNextWindowSize(kDisplaySize);
                    ImGui::Begin("##Host", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
                    IconButton(icon, "tooltip", "button");
                    button = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
                    const ImU32 textColour = ImGui::GetColorU32(ImGuiCol_Text);
                    for (const ImDrawVert& vertex : ImGui::GetWindowDrawList()->VtxBuffer) {
                        if (vertex.col == textColour) {
                            quad.Add(vertex.pos);
                            uv.Add(vertex.uv);
                        }
                    }
                    ImGui::End();
                    ImGui::Render();
                }
                const Box ink = InkOfQuad(quad, uv);
                return {ImVec2(ink.min.x - button.min.x, ink.min.y - button.min.y), ImVec2(button.max.x - ink.max.x, button.max.y - ink.max.y)};
            }

            /// The part of @p quad whose texels of the atlas are not see-through
            static Box InkOfQuad(const Box& quad, const Box& uv) {
                Box ink;
                ImTextureData* const atlas = ImGui::GetIO().Fonts->TexData;
                if (atlas == nullptr || quad.min.x >= quad.max.x) {
                    ADD_FAILURE() << "no glyph was drawn";
                    return ink;
                }
                const Box texels{ImVec2(uv.min.x * atlas->Width, uv.min.y * atlas->Height), ImVec2(uv.max.x * atlas->Width, uv.max.y * atlas->Height)};
                const ImVec2 unitsPerTexel((quad.max.x - quad.min.x) / (texels.max.x - texels.min.x), (quad.max.y - quad.min.y) / (texels.max.y - texels.min.y));
                for (int y = static_cast<int>(std::round(texels.min.y)); y < static_cast<int>(std::round(texels.max.y)); ++y) {
                    for (int x = static_cast<int>(std::round(texels.min.x)); x < static_cast<int>(std::round(texels.max.x)); ++x) {
                        const auto* pixel = static_cast<const uint8_t*>(atlas->GetPixelsAt(x, y));
                        if (pixel[atlas->BytesPerPixel - 1] >= kVisibleAlpha) {
                            const ImVec2 at(quad.min.x + (x - texels.min.x) * unitsPerTexel.x, quad.min.y + (y - texels.min.y) * unitsPerTexel.y);
                            ink.Add(at);
                            ink.Add(ImVec2(at.x + unitsPerTexel.x, at.y + unitsPerTexel.y));
                        }
                    }
                }
                return ink;
            }

            ImGuiFontBuffers buffers;
            ImGuiFonts fonts;
        };

    }  // namespace

    TEST_P(IconButtonTest, ASymmetricIconSitsInTheMiddleOfItsSquare) {
        ASSERT_NE(fonts.ui, nullptr);
        for (const char* icon : {ICON_LC_SQUARE, ICON_LC_PLUS, ICON_LC_CIRCLE}) {
            const Margins margins = MeasureInk(icon);
            EXPECT_LE(std::abs(margins.before.x - margins.after.x), kMaxMarginDifference) << "left " << margins.before.x << ", right " << margins.after.x;
            EXPECT_LE(std::abs(margins.before.y - margins.after.y), kMaxMarginDifference) << "top " << margins.before.y << ", bottom " << margins.after.y;
        }
    }

    INSTANTIATE_TEST_SUITE_P(Densities, IconButtonTest,
                             ::testing::Combine(::testing::Values(1.0f, 2.0f), ::testing::Values(ImGuiSizeProfile(ImGuiSizeProfile::Pointer), ImGuiSizeProfile(ImGuiSizeProfile::Touch))));

}  // namespace BECore::Tests
