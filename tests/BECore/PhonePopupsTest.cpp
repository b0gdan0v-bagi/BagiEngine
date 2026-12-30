// The popups of the Phone layout stay inside the work area: the helpers of PhoneWindowPlacement, and the real command palette (the modals of the editor have their
// cases next to their own code: PanelInterpreterTest, AppEditorCommandsTest, ToastOverlayTest).

#include <Common/EngineEnvironment.h>
#include <Common/ImGuiHarness.h>
#include <Common/Printers.h>
#include <Widgets/EditorLayout/CommandPalette.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/PhoneWindowPlacement.h>
#include <Widgets/ImGuiTheme.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDesktopDisplay{1280.0f, 720.0f};
        constexpr ImVec2 kPortrait{360.0f, 640.0f};
        constexpr ImVec2 kLandscape{640.0f, 360.0f};
        // The font of a popup is not exactly the one the margin was taken from
        constexpr float kTolerance = 1.0f;
        constexpr const char* kModal = "A modal##PhonePopups";
        constexpr float kLongWrapWidth = 900.0f;
        constexpr const char* kLongText =
            "A text that is far longer than a phone is wide: it has to wrap at the edge of the work area, and the window must not grow past it, however many words follow.";

        /// An ImGui context with no backend and the Touch sizes that the Phone layout has, over a display of the test's choice
        class PhonePopupsTest : public ::testing::Test, public ImGuiHarness {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _layout = GetActiveEditorLayout();
                StartImGui({.itemIndex = false});
                Use(kDesktopDisplay, EditorLayoutKind::Desktop);
            }

            void TearDown() override {
                SetActiveEditorLayout(_layout);
                StopImGui();
            }

            /// The display and the layout in force, with the sizes that go with it
            void Use(ImVec2 display, EditorLayoutKind layout) {
                SetActiveEditorLayout(layout);
                ImGui::GetIO().DisplaySize = display;
                const ImGuiSizeProfile profile = layout == EditorLayoutKind::Phone ? ImGuiSizeProfile::Touch : ImGuiSizeProfile::Pointer;
                ImGuiStyle& style = ImGui::GetStyle();
                ApplyImGuiTheme(style, 1.0f, profile);
                style.FontScaleDpi = GetImGuiFontFactor(profile);
            }

            void OnDraw() override {
                if (_draw) {
                    _draw();
                }
            }

            /// A modal that wraps a long text at what PhonePopupWrapPos says, sized by its content, drawn until it settles
            [[nodiscard]] const ImGuiWindow* Modal() {
                _draw = [] {
                    ImGui::OpenPopup(kModal);
                    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
                    ConstrainNextPopup();
                    if (ImGui::BeginPopupModal(kModal, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
                        ImGui::PushTextWrapPos(PhonePopupWrapPos(kLongWrapWidth));
                        ImGui::TextUnformatted(kLongText);
                        ImGui::PopTextWrapPos();
                        ImGui::Button("OK");
                        ImGui::EndPopup();
                    }
                };
                Settle();
                _draw = {};
                return ImGui::FindWindowByName(kModal);
            }

            /// The palette open over the editor's own command list, drawn a few frames
            [[nodiscard]] const ImGuiWindow* PaletteWindow() {
                CommandPalette palette;
                const auto gather = [] {
                    FindSources sources;
                    sources.commands = GetEditorCommands();
                    return sources;
                };
                palette.Open();
                _draw = [&] { static_cast<void>(palette.Draw(gather, 0, std::nullopt)); };
                Settle();
                _draw = {};
                const ImGuiContext& context = *ImGui::GetCurrentContext();
                return context.OpenPopupStack.empty() ? nullptr : context.OpenPopupStack[0].Window;
            }

            /// Inside the area by the margin the layout keeps, which is more than ImGui's own clamp of a popup to the display
            static void ExpectInsideWorkArea(const ImGuiWindow& window, ImVec2 display) {
                const float margin = ImGui::GetFontSize() * kPhonePopupMarginEm;
                EXPECT_GE(window.Pos.x, margin - kTolerance);
                EXPECT_GE(window.Pos.y, margin - kTolerance);
                EXPECT_LE(window.Pos.x + window.Size.x, display.x - margin + kTolerance);
                EXPECT_LE(window.Pos.y + window.Size.y, display.y - margin + kTolerance);
            }

            EditorLayoutKind _layout = EditorLayoutKind::Desktop;
            MoveOnlyFunction<void()> _draw;
        };

    }  // namespace

    TEST_F(PhonePopupsTest, TheHelpersAreTheDesktopValuesInDesktopAndFitTheWorkAreaInPhone) {
        ImGui::NewFrame();
        EXPECT_EQ(PhonePopupWidth(kLongWrapWidth), kLongWrapWidth);
        EXPECT_EQ(PhonePopupWrapPos(kLongWrapWidth), kLongWrapWidth);
        EXPECT_EQ(PhonePopupHeight(240.0f), 240.0f);
        ImGui::EndFrame();

        Use(kPortrait, EditorLayoutKind::Phone);
        ImGui::NewFrame();
        const float margin = ImGui::GetFontSize() * kPhonePopupMarginEm;
        EXPECT_EQ(PhonePopupWidth(kLongWrapWidth), kPortrait.x - 2.0f * margin);
        EXPECT_EQ(PhonePopupWidth(100.0f), 100.0f) << "a popup narrower than the area keeps its width";
        EXPECT_LT(PhonePopupWrapPos(kLongWrapWidth), PhonePopupWidth(kLongWrapWidth));
        EXPECT_LE(PhonePopupHeight(kLongWrapWidth), kPortrait.y);
        ImGui::EndFrame();
    }

    TEST_F(PhonePopupsTest, ALongModalIsInsideTheWorkAreaAtTheShapesOfAPhone) {
        for (const ImVec2 display : {kPortrait, kLandscape}) {
            Use(display, EditorLayoutKind::Phone);
            const ImGuiWindow* const modal = Modal();
            ASSERT_NE(modal, nullptr) << display.x;
            ExpectInsideWorkArea(*modal, display);
            ImGui::GetCurrentContext()->OpenPopupStack.clear();
        }
    }

    TEST_F(PhonePopupsTest, InDesktopAModalIsAsWideAsItsTextAsksFor) {
        const ImGuiWindow* const modal = Modal();
        ASSERT_NE(modal, nullptr);
        EXPECT_GT(modal->Size.x, kPortrait.x);
        ExpectInsideWorkArea(*modal, kDesktopDisplay);
    }

    TEST_F(PhonePopupsTest, ThePaletteIsInsideTheWorkAreaAndItsListShrinksWhereTheHeightIsShort) {
        Use(kPortrait, EditorLayoutKind::Phone);
        const ImGuiWindow* const portrait = PaletteWindow();
        ASSERT_NE(portrait, nullptr);
        ExpectInsideWorkArea(*portrait, kPortrait);
        const float portraitHeight = portrait->Size.y;
        ImGui::GetCurrentContext()->OpenPopupStack.clear();

        Use(kLandscape, EditorLayoutKind::Phone);
        const ImGuiWindow* const landscape = PaletteWindow();
        ASSERT_NE(landscape, nullptr);
        ExpectInsideWorkArea(*landscape, kLandscape);
        EXPECT_LT(landscape->Size.y, portraitHeight);
    }

    TEST_F(PhonePopupsTest, InDesktopThePaletteIsAsWideAsBefore) {
        const ImGuiWindow* const palette = PaletteWindow();
        ASSERT_NE(palette, nullptr);
        EXPECT_GT(palette->Size.x, kPortrait.x);
    }

}  // namespace BECore::Tests
