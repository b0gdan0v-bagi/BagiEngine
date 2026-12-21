#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/MainWindow/KeyboardInset.h>
#include <BECore/MainWindow/MainWindowManager.h>
#include <BECore/RefCounted/New.h>
#include <Common/Printers.h>
#include <Common/RecordingTextHandler.h>
#include <Common/RecordingTextWindow.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/PhoneWindowPlacement.h>
#include <Widgets/ImGuiSoftKeyboard.h>
#include <Widgets/ImGuiTheme.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
        constexpr float kInfinity = std::numeric_limits<float>::infinity();
        constexpr float kMargin = 10.0f;
        constexpr float kWindowTop = 100.0f;
        constexpr float kWindowBottom = 400.0f;

        void ExpectInsets(ImVec4 insets, float left, float top, float right, float bottom) {
            EXPECT_FLOAT_EQ(insets.x, left);
            EXPECT_FLOAT_EQ(insets.y, top);
            EXPECT_FLOAT_EQ(insets.z, right);
            EXPECT_FLOAT_EQ(insets.w, bottom);
        }

        ImGuiPlatformImeData ImeDataAt(float x, float y, float lineHeight) {
            ImGuiPlatformImeData data;
            data.WantVisible = true;
            data.WantTextInput = true;
            data.InputPos = ImVec2(x, y);
            data.InputLineHeight = lineHeight;
            return data;
        }

    }  // namespace

    TEST(ImGuiSoftKeyboardTest, TheRequestIsTheFieldsLineInWindowUnits) {
        const TextInputRequest request = TextInputRequestOf(ImeDataAt(250.0f, 340.0f, 18.0f), Vec2(0.0f, 0.0f));
        EXPECT_FLOAT_EQ(request.area.x, 250.0f);
        EXPECT_FLOAT_EQ(request.area.y, 340.0f);
        EXPECT_FLOAT_EQ(request.area.h, 18.0f);
        EXPECT_GT(request.area.w, 0.0f);
        EXPECT_FALSE(request.digitsOnly);
    }

    TEST(ImGuiSoftKeyboardTest, ARequestIsRelativeToTheViewportThatHoldsTheField) {
        const TextInputRequest request = TextInputRequestOf(ImeDataAt(1250.0f, 340.0f, 18.0f), Vec2(1000.0f, 40.0f));
        EXPECT_FLOAT_EQ(request.area.x, 250.0f);
        EXPECT_FLOAT_EQ(request.area.y, 300.0f);
    }

    TEST(ImGuiSoftKeyboardTest, AFieldThatStartsTypingStartsTheKeyboardWhateverTheGameDoes) {
        for (const bool game : {false, true}) {
            for (const bool changed : {false, true}) {
                EXPECT_EQ(DecideTextInput(false, true, game, changed), SoftKeyboardAction::Start);
            }
        }
    }

    TEST(ImGuiSoftKeyboardTest, TheSameFieldMovesOnlyWhenItsRequestChanged) {
        EXPECT_EQ(DecideTextInput(true, true, false, true), SoftKeyboardAction::Move);
        EXPECT_EQ(DecideTextInput(true, true, false, false), SoftKeyboardAction::None);
        EXPECT_EQ(DecideTextInput(true, true, true, false), SoftKeyboardAction::None);
    }

    TEST(ImGuiSoftKeyboardTest, AFieldLettingGoStopsTheKeyboardUnlessAGameFieldHoldsIt) {
        EXPECT_EQ(DecideTextInput(true, false, false, false), SoftKeyboardAction::Stop);
        EXPECT_EQ(DecideTextInput(true, false, false, true), SoftKeyboardAction::Stop);
        EXPECT_EQ(DecideTextInput(true, false, true, false), SoftKeyboardAction::None);
        EXPECT_EQ(DecideTextInput(true, false, true, true), SoftKeyboardAction::None);
    }

    TEST(ImGuiSoftKeyboardTest, NothingTypingBeforeOrNowDoesNothing) {
        for (const bool game : {false, true}) {
            for (const bool changed : {false, true}) {
                EXPECT_EQ(DecideTextInput(false, false, game, changed), SoftKeyboardAction::None);
            }
        }
    }

    TEST(ImGuiSoftKeyboardTest, TheInsetIsTheCoveredBottomOfTheCanvasInWindowUnits) {
        // A canvas of 400 CSS pixels shows a window of 800 units: one pixel is two units
        EXPECT_FLOAT_EQ(KeyboardInsetUnits(700.0f, 400.0f, 400.0f, 800.0f), 600.0f);
        EXPECT_FLOAT_EQ(KeyboardInsetUnits(700.0f, 400.0f, 800.0f, 800.0f), 300.0f);
    }

    TEST(ImGuiSoftKeyboardTest, NoKeyboardMeansNoInset) {
        EXPECT_FLOAT_EQ(KeyboardInsetUnits(700.0f, 700.0f, 400.0f, 800.0f), 0.0f);
        EXPECT_FLOAT_EQ(KeyboardInsetUnits(700.0f, 900.0f, 400.0f, 800.0f), 0.0f);
    }

    TEST(ImGuiSoftKeyboardTest, ADegenerateCanvasOrWindowHasNoInset) {
        EXPECT_FLOAT_EQ(KeyboardInsetUnits(700.0f, 400.0f, 0.0f, 800.0f), 0.0f);
        EXPECT_FLOAT_EQ(KeyboardInsetUnits(700.0f, 400.0f, 400.0f, 0.0f), 0.0f);
        EXPECT_FLOAT_EQ(KeyboardInsetUnits(700.0f, 400.0f, -400.0f, 800.0f), 0.0f);
        EXPECT_FLOAT_EQ(KeyboardInsetUnits(kNaN, 400.0f, 400.0f, 800.0f), 0.0f);
        EXPECT_FLOAT_EQ(KeyboardInsetUnits(700.0f, kInfinity, 400.0f, 800.0f), 0.0f);
    }

    TEST(ImGuiSoftKeyboardTest, TheKeyboardLiesOverTheSafeBottomSoTheLargerOfTheTwoCounts) {
        const WindowInsets safe{.top = 20.0f, .right = 30.0f, .bottom = 40.0f, .left = 10.0f};
        const Vec2 window(400.0f, 800.0f);
        const ImVec2 viewport(400.0f, 800.0f);
        ExpectInsets(MainWorkAreaInsets(safe, 0.0f, window, viewport), 10.0f, 20.0f, 30.0f, 40.0f);
        ExpectInsets(MainWorkAreaInsets(safe, 300.0f, window, viewport), 10.0f, 20.0f, 30.0f, 300.0f);
        ExpectInsets(MainWorkAreaInsets(safe, 25.0f, window, viewport), 10.0f, 20.0f, 30.0f, 40.0f);
        ExpectInsets(MainWorkAreaInsets({}, 300.0f, window, viewport), 0.0f, 0.0f, 0.0f, 300.0f);
    }

    TEST(ImGuiSoftKeyboardTest, InsetsAreScaledToAViewportThatCountsInOtherUnits) {
        const WindowInsets safe{.top = 20.0f, .right = 30.0f, .bottom = 40.0f, .left = 10.0f};
        ExpectInsets(MainWorkAreaInsets(safe, 100.0f, Vec2(400.0f, 800.0f), ImVec2(800.0f, 1600.0f)), 20.0f, 40.0f, 60.0f, 200.0f);
    }

    TEST(ImGuiSoftKeyboardTest, InsetsAreNeverNegativeAndLeaveNoLessThanNothing) {
        const Vec2 window(400.0f, 800.0f);
        const ImVec2 viewport(400.0f, 800.0f);
        ExpectInsets(MainWorkAreaInsets({.top = -5.0f, .right = kNaN, .bottom = -1.0f, .left = kInfinity}, -50.0f, window, viewport), 0.0f, 0.0f, 0.0f, 0.0f);
        ExpectInsets(MainWorkAreaInsets({.top = 500.0f, .right = 300.0f, .left = 300.0f}, 5000.0f, window, viewport), 300.0f, 500.0f, 100.0f, 300.0f);
    }

    TEST(ImGuiSoftKeyboardTest, AFieldInsideTheWindowIsNotScrolled) {
        EXPECT_FLOAT_EQ(ScrollToKeepVisible(200.0f, 220.0f, kWindowTop, kWindowBottom, kMargin), 0.0f);
        // On the edge of the margin still inside
        EXPECT_FLOAT_EQ(ScrollToKeepVisible(kWindowTop + kMargin, 200.0f, kWindowTop, kWindowBottom, kMargin), 0.0f);
        EXPECT_FLOAT_EQ(ScrollToKeepVisible(300.0f, kWindowBottom - kMargin, kWindowTop, kWindowBottom, kMargin), 0.0f);
    }

    TEST(ImGuiSoftKeyboardTest, AFieldBelowScrollsDownToTheMargin) {
        EXPECT_FLOAT_EQ(ScrollToKeepVisible(450.0f, 470.0f, kWindowTop, kWindowBottom, kMargin), 80.0f);
    }

    TEST(ImGuiSoftKeyboardTest, AFieldAboveScrollsUpToTheMargin) {
        EXPECT_FLOAT_EQ(ScrollToKeepVisible(60.0f, 80.0f, kWindowTop, kWindowBottom, kMargin), -50.0f);
    }

    TEST(ImGuiSoftKeyboardTest, ATightWindowKeepsLessAroundTheFieldRatherThanCuttingIt) {
        const float height = kWindowBottom - kWindowTop - kMargin;
        EXPECT_FLOAT_EQ(ScrollToKeepVisible(500.0f, 500.0f + height, kWindowTop, kWindowBottom, kMargin), 500.0f - kWindowTop - 0.5f * kMargin);
    }

    TEST(ImGuiSoftKeyboardTest, AFieldTallerThanTheWindowKeepsItsTopEdge) {
        EXPECT_FLOAT_EQ(ScrollToKeepVisible(150.0f, 700.0f, kWindowTop, kWindowBottom, kMargin), 40.0f);
        EXPECT_FLOAT_EQ(ScrollToKeepVisible(50.0f, 700.0f, kWindowTop, kWindowBottom, kMargin), -60.0f);
    }

    TEST(ImGuiSoftKeyboardTest, ANonFiniteRectScrollsNothing) {
        EXPECT_FLOAT_EQ(ScrollToKeepVisible(kNaN, 220.0f, kWindowTop, kWindowBottom, kMargin), 0.0f);
        EXPECT_FLOAT_EQ(ScrollToKeepVisible(200.0f, kInfinity, kWindowTop, kWindowBottom, kMargin), 0.0f);
    }

    namespace {

        constexpr ImVec2 kDisplaySize{400.0f, 800.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 8;
        constexpr int kFieldCount = 40;
        constexpr int kDialogHeaderLines = 8;
        constexpr size_t kFieldSize = 32;
        constexpr float kKeyboardHeight = 300.0f;
        constexpr float kTolerance = 1.0f;

        int gPreviousImeDataCalls = 0;

        void CountingImeData(ImGuiContext*, ImGuiViewport*, ImGuiPlatformImeData*) {
            ++gPreviousImeDataCalls;
        }

        /// A Phone page of text fields in an ImGui context with no backend, a fake main window that takes the text input, and the soft keyboard stepped as the widget steps it
        class ImGuiSoftKeyboardFieldTest : public ::testing::Test {
        protected:
            void SetUp() override {
                _window = New<RecordingTextWindow>();
                _window->width = static_cast<int>(kDisplaySize.x);
                _window->height = static_cast<int>(kDisplaySize.y);
                CoreManager::GetMainWindowManager().SetMainWindow(_window);
                _profile = GetActiveImGuiSizeProfile();
                _layout = GetActiveEditorLayout();
                SetActiveEditorLayout(EditorLayoutKind::Phone);
                SetPhonePageArea(EditorPanelIds::kConsole, 0.0f);
                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = kDisplaySize;
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
                io.Fonts->AddFontDefault();
                gPreviousImeDataCalls = 0;
                _fields.resize(kFieldCount);
                _rects.resize(kFieldCount);
                // The fields' places are known after a frame, and the page's size after two
                Frames(kSettleFrames);
            }

            void TearDown() override {
                CoreManager::GetUIInput().GetTextInput().Blur();
                _keyboard.Uninstall();
                ImGui::DestroyContext();
                ClearPhonePageArea();
                SetActiveEditorLayout(_layout);
                SetActiveImGuiSizeProfile(_profile);
                CoreManager::GetMainWindowManager().SetMainWindow(IntrusivePtr<IMainWindow>());
            }

            void Frame() {
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                ImGui::NewFrame();
                _keyboard.Update();
                ImGuiWindowFlags flags = ImGuiWindowFlags_None;
                if (BeginPhonePage(EditorPanelIds::kConsole, PhoneWindowRole::Page, flags)) {
                    ImGui::Begin("Page", nullptr, flags);
                    if (_scrollTo) {
                        ImGui::SetScrollY(*_scrollTo);
                        _scrollTo.reset();
                    }
                    if (_inChild) {
                        ImGui::Button("Save");
                        ImGui::BeginChild("##fields", ImVec2(0.0f, 0.0f), true);
                    }
                    for (int i = 0; i < kFieldCount; ++i) {
                        ImGui::PushID(i);
                        ImGui::InputText("##field", _fields[i].data(), kFieldSize);
                        _rects[i] = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
                        ImGui::PopID();
                    }
                    if (_inChild) {
                        ImGui::EndChild();
                    }
                    ImGui::End();
                }
                if (_inModal) {
                    DrawModal();
                }
                ImGui::Render();
            }

            // A dialog as the editor's are: in the middle, as high as what it holds; its field is the first of _rects
            void DrawModal() {
                if (!ImGui::IsPopupOpen("Dialog")) {
                    ImGui::OpenPopup("Dialog");
                }
                ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
                // As the editor's popups: never higher than the work area, so it scrolls when the keyboard leaves less
                ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImGui::GetMainViewport()->WorkSize);
                if (ImGui::BeginPopupModal("Dialog", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                    for (int line = 0; line < kDialogHeaderLines; ++line) {
                        ImGui::TextUnformatted("About the node");
                    }
                    ImGui::InputText("##name", _fields[0].data(), kFieldSize);
                    _rects[0] = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
                    ImGui::Button("OK");
                    ImGui::EndPopup();
                }
            }

            void Frames(int count = kSettleFrames) {
                for (int i = 0; i < count; ++i) {
                    Frame();
                }
            }

            [[nodiscard]] ImVec2 CenterOf(int field) const {
                return {(_rects[field].first.x + _rects[field].second.x) * 0.5f, (_rects[field].first.y + _rects[field].second.y) * 0.5f};
            }

            void ClickAt(ImVec2 position) {
                ImGuiIO& io = ImGui::GetIO();
                io.AddMousePosEvent(position.x, position.y);
                Frames(2);
                io.AddMouseButtonEvent(0, true);
                Frames(2);
                io.AddMouseButtonEvent(0, false);
                Frames(2);
            }

            void ClickField(int field) {
                ClickAt(CenterOf(field));
            }

            [[nodiscard]] ImGuiWindow* Page() const {
                return ImGui::FindWindowByName("Page");
            }

            IntrusivePtr<RecordingTextWindow> _window;
            ImGuiSoftKeyboard _keyboard;
            Vector<Array<char, kFieldSize>> _fields;
            Vector<Pair<ImVec2, ImVec2>> _rects;
            Optional<float> _scrollTo;
            bool _inChild = false;  ///< the fields are in a child that fills the page under a button
            bool _inModal = false;  ///< a modal with a field lies over the page
            EditorLayoutKind _layout = EditorLayoutKind::Desktop;
            ImGuiSizeProfile _profile = ImGuiSizeProfile::Pointer;
        };

    }  // namespace

    TEST_F(ImGuiSoftKeyboardFieldTest, AFieldThatGetsTheKeyboardStartsTextInputOnceWithItsPlace) {
        _keyboard.Install();
        Frames();
        ASSERT_TRUE(_window->starts.empty());
        ClickField(3);
        Frames();
        ASSERT_EQ(_window->starts.size(), 1u);
        const Rect area = _window->starts[0].area;
        EXPECT_GE(area.y, _rects[3].first.y - kTolerance);
        EXPECT_LE(area.y + area.h, _rects[3].second.y + kTolerance);
        EXPECT_GE(area.x, _rects[3].first.x - kTolerance);
        EXPECT_FALSE(_window->starts[0].digitsOnly);
        EXPECT_TRUE(_window->active);
        EXPECT_EQ(_window->stops, 0);
    }

    TEST_F(ImGuiSoftKeyboardFieldTest, LeavingTheFieldStopsTextInput) {
        _keyboard.Install();
        ClickField(3);
        Frames();
        ASSERT_TRUE(_window->active);
        ImGui::ClearActiveID();
        Frames();
        EXPECT_EQ(_window->stops, 1);
        EXPECT_FALSE(_window->active);
    }

    TEST_F(ImGuiSoftKeyboardFieldTest, AFieldOfTheGameKeepsTheKeyboardWhenImGuiLetsGo) {
        _keyboard.Install();
        RecordingTextHandler gameField;
        CoreManager::GetUIInput().GetTextInput().Focus(gameField);
        ClickField(3);
        Frames();
        ASSERT_GE(_window->starts.size(), 2u);
        ImGui::ClearActiveID();
        Frames();
        EXPECT_EQ(_window->stops, 0);
        EXPECT_TRUE(_window->active);
        CoreManager::GetUIInput().GetTextInput().Release(gameField);
    }

    TEST_F(ImGuiSoftKeyboardFieldTest, TheHookOfTheBackendStillRunsAndComesBackAtUninstall) {
        ImGui::GetPlatformIO().Platform_SetImeDataFn = &CountingImeData;
        _keyboard.Install();
        ClickField(3);
        Frames();
        EXPECT_GT(gPreviousImeDataCalls, 0);
        _keyboard.Uninstall();
        EXPECT_EQ(ImGui::GetPlatformIO().Platform_SetImeDataFn, &CountingImeData);
        EXPECT_EQ(ImGui::GetPlatformIO().Platform_GetWindowWorkAreaInsets, nullptr);
    }

    TEST_F(ImGuiSoftKeyboardFieldTest, TheWorkAreaAndAPhonePageEndAboveTheKeyboard) {
        _keyboard.Install();
        Frames();
        ASSERT_NE(Page(), nullptr);
        EXPECT_NEAR(ImGui::GetMainViewport()->WorkSize.y, kDisplaySize.y, kTolerance);
        EXPECT_NEAR(Page()->Size.y, kDisplaySize.y, kTolerance);
        _window->keyboardInset = kKeyboardHeight;
        Frames();
        EXPECT_NEAR(ImGui::GetMainViewport()->WorkSize.y, kDisplaySize.y - kKeyboardHeight, kTolerance);
        EXPECT_NEAR(Page()->Pos.y + Page()->Size.y, kDisplaySize.y - kKeyboardHeight, kTolerance);
        _window->keyboardInset = 0.0f;
        Frames();
        EXPECT_NEAR(ImGui::GetMainViewport()->WorkSize.y, kDisplaySize.y, kTolerance);
    }

    TEST_F(ImGuiSoftKeyboardFieldTest, ANegativeOrHugeInsetIsKeptInsideTheViewport) {
        _keyboard.Install();
        _window->keyboardInset = -50.0f;
        Frames();
        EXPECT_NEAR(ImGui::GetMainViewport()->WorkSize.y, kDisplaySize.y, kTolerance);
        _window->keyboardInset = 5.0f * kDisplaySize.y;
        Frames();
        EXPECT_GE(ImGui::GetMainViewport()->WorkSize.y, 0.0f);
    }

    TEST_F(ImGuiSoftKeyboardFieldTest, UnderTheTouchProfileTheWorkAreaAndAPhonePageLieInsideTheSafeArea) {
        _keyboard.Install();
        SetActiveImGuiSizeProfile(ImGuiSizeProfile::Touch);
        _window->safeArea = Rect(20.0f, 50.0f, 360.0f, 720.0f);
        Frames();
        const ImGuiViewport* const viewport = ImGui::GetMainViewport();
        EXPECT_NEAR(viewport->WorkPos.x, 20.0f, kTolerance);
        EXPECT_NEAR(viewport->WorkPos.y, 50.0f, kTolerance);
        EXPECT_NEAR(viewport->WorkSize.x, 360.0f, kTolerance);
        EXPECT_NEAR(viewport->WorkSize.y, 720.0f, kTolerance);
        ASSERT_NE(Page(), nullptr);
        EXPECT_NEAR(Page()->Pos.x, 20.0f, kTolerance);
        EXPECT_NEAR(Page()->Pos.y, 50.0f, kTolerance);
        EXPECT_NEAR(Page()->Pos.y + Page()->Size.y, 770.0f, kTolerance);
        // The keyboard covers the safe bottom: its height alone is taken off, not on top of it
        _window->keyboardInset = kKeyboardHeight;
        Frames();
        EXPECT_NEAR(viewport->WorkPos.y + viewport->WorkSize.y, kDisplaySize.y - kKeyboardHeight, kTolerance);
    }

    TEST_F(ImGuiSoftKeyboardFieldTest, UnderThePointerProfileTheSafeAreaIsNotKeptClear) {
        _keyboard.Install();
        SetActiveImGuiSizeProfile(ImGuiSizeProfile::Pointer);
        _window->safeArea = Rect(20.0f, 50.0f, 360.0f, 720.0f);
        Frames();
        const ImGuiViewport* const viewport = ImGui::GetMainViewport();
        EXPECT_NEAR(viewport->WorkPos.x, 0.0f, kTolerance);
        EXPECT_NEAR(viewport->WorkPos.y, 0.0f, kTolerance);
        EXPECT_NEAR(viewport->WorkSize.x, kDisplaySize.x, kTolerance);
        EXPECT_NEAR(viewport->WorkSize.y, kDisplaySize.y, kTolerance);
    }

    TEST_F(ImGuiSoftKeyboardFieldTest, AFieldBelowTheShrunkWindowIsScrolledInside) {
        _keyboard.Install();
        Frames();
        // A field in the lower third of the page: in view without a keyboard, under it with one
        int low = 0;
        while (low + 1 < kFieldCount && _rects[low].first.y < 0.7f * kDisplaySize.y) {
            ++low;
        }
        ASSERT_LT(_rects[low].second.y, kDisplaySize.y);
        ClickField(low);
        ASSERT_TRUE(_window->active);
        _window->keyboardInset = kKeyboardHeight;
        Frames();
        EXPECT_GT(Page()->Scroll.y, 0.0f);
        const float windowBottom = kDisplaySize.y - kKeyboardHeight;
        EXPECT_LE(_rects[low].second.y, windowBottom + kTolerance);
        EXPECT_GE(_rects[low].first.y, Page()->Pos.y - kTolerance);
    }

    TEST_F(ImGuiSoftKeyboardFieldTest, AFieldInAChildStaysInViewWhenTheKeyboardLeavesThePageLittleRoom) {
        _keyboard.Install();
        _inChild = true;
        Frames();
        // As a landscape phone: the room ends above the child's own top, or leaves the child less than a field
        for (const float frames : {1.5f, 2.6f}) {
            ClickField(5);
            ASSERT_TRUE(_window->active) << frames;
            const ImGuiID field = ImGui::GetActiveID();
            const float windowBottom = frames * ImGui::GetFrameHeight();
            _window->keyboardInset = kDisplaySize.y - windowBottom;
            Frames();
            ASSERT_EQ(ImGui::GetActiveID(), field) << frames;
            const ImGuiWindow* const child = ImGui::GetCurrentContext()->ActiveIdWindow;
            EXPECT_GE(_rects[5].first.y, std::max(0.0f, child->InnerRect.Min.y) - kTolerance) << frames;
            EXPECT_LE(_rects[5].second.y, std::min(windowBottom, child->InnerRect.Max.y) + kTolerance) << frames;
            ImGui::ClearActiveID();
            _window->keyboardInset = 0.0f;
            _scrollTo = 0.0f;
            Frames();
        }
    }

    TEST_F(ImGuiSoftKeyboardFieldTest, ADialogIsLiftedSoThatItsFieldStaysAboveTheKeyboard) {
        _keyboard.Install();
        _inModal = true;
        Frames();
        const ImVec2 place = _rects[0].first;
        // As a landscape phone: the keyboard reaches the dialog's field, or leaves less than the dialog is high
        for (const float room : {_rects[0].first.y - ImGui::GetFrameHeight(), 6.0f * ImGui::GetFrameHeight()}) {
            ClickField(0);
            ASSERT_TRUE(_window->active) << room;
            const ImGuiID field = ImGui::GetActiveID();
            _window->keyboardInset = kDisplaySize.y - room;
            Frames();
            ASSERT_EQ(ImGui::GetActiveID(), field) << room;
            const ImGuiWindow* const dialog = ImGui::GetCurrentContext()->ActiveIdWindow;
            EXPECT_GE(_rects[0].first.y, std::max(0.0f, dialog->InnerRect.Min.y) - kTolerance) << room;
            EXPECT_LE(_rects[0].second.y, std::min(room, dialog->InnerRect.Max.y) + kTolerance) << room;
            ImGui::ClearActiveID();
            _window->keyboardInset = 0.0f;
            Frames();
            EXPECT_FLOAT_EQ(_rects[0].first.y, place.y) << room;
        }
    }

    TEST_F(ImGuiSoftKeyboardFieldTest, APersonsScrollAfterwardsIsNotUndone) {
        _keyboard.Install();
        Frames();
        int low = 0;
        while (low + 1 < kFieldCount && _rects[low].first.y < 0.7f * kDisplaySize.y) {
            ++low;
        }
        ClickField(low);
        _window->keyboardInset = kKeyboardHeight;
        Frames();
        ASSERT_GT(Page()->Scroll.y, 0.0f);
        _scrollTo = 0.0f;
        Frames();
        EXPECT_FLOAT_EQ(Page()->Scroll.y, 0.0f);
    }

    TEST_F(ImGuiSoftKeyboardFieldTest, AKeyboardThePersonClosedEndsTheFieldAndIsNotOpenedAgain) {
        _keyboard.Install();
        ClickField(3);
        _window->keyboardInset = kKeyboardHeight;
        Frames();
        ASSERT_NE(ImGui::GetActiveID(), 0u);
        // What the platform does: text input ends at once, and the window gets its room back a little later
        _window->active = false;
        const size_t starts = _window->starts.size();
        Frames(1);
        _window->keyboardInset = 0.0f;
        Frames();
        EXPECT_EQ(ImGui::GetActiveID(), 0u);
        EXPECT_EQ(_window->starts.size(), starts);
        ClickField(3);
        EXPECT_TRUE(_window->active);
    }

    TEST_F(ImGuiSoftKeyboardFieldTest, WithNoKeyboardOnTheScreenAFieldOutlivesTheWindowsTextInput) {
        _keyboard.Install();
        ClickField(3);
        Frames();
        _window->active = false;
        Frames();
        EXPECT_NE(ImGui::GetActiveID(), 0u);
    }

    TEST_F(ImGuiSoftKeyboardFieldTest, WithNoInsetNothingIsScrolled) {
        _keyboard.Install();
        Frames();
        int low = 0;
        while (low + 1 < kFieldCount && _rects[low].first.y < 0.7f * kDisplaySize.y) {
            ++low;
        }
        ClickField(low);
        Frames();
        EXPECT_FLOAT_EQ(Page()->Scroll.y, 0.0f);
        EXPECT_NEAR(ImGui::GetMainViewport()->WorkSize.y, kDisplaySize.y, kTolerance);
    }

    namespace {

        String TextOf(const Array<char, kFieldSize>& field) {
            return String(field.data());
        }

    }  // namespace

    TEST_F(ImGuiSoftKeyboardFieldTest, TextTypedThroughTheSinkAppearsInTheFocusedField) {
        ImGuiWebTextSink sink;
        EXPECT_FALSE(sink.HasFocus());
        ClickField(3);
        Frames();
        ASSERT_TRUE(sink.HasFocus());
        RouteWebTextEvent(sink, kWebTextCodeText, "ab", true);
        RouteWebTextEvent(sink, kWebTextCodeText, "в", true);
        Frames();
        EXPECT_EQ(TextOf(_fields[3]), "abв");
        EXPECT_EQ(TextOf(_fields[2]), "");
    }

    TEST_F(ImGuiSoftKeyboardFieldTest, BackspaceThroughTheSinkDeletesOneCharacter) {
        ImGuiWebTextSink sink;
        ClickField(3);
        Frames();
        RouteWebTextEvent(sink, kWebTextCodeText, "abc", true);
        Frames();
        RouteWebTextEvent(sink, kWebTextCodeBackspace, {}, true);
        Frames();
        EXPECT_EQ(TextOf(_fields[3]), "ab");
    }

    TEST_F(ImGuiSoftKeyboardFieldTest, EnterThroughTheSinkEndsASingleLineField) {
        ImGuiWebTextSink sink;
        ClickField(3);
        Frames();
        RouteWebTextEvent(sink, kWebTextCodeText, "ab", true);
        Frames();
        ASSERT_NE(ImGui::GetActiveID(), 0u);
        RouteWebTextEvent(sink, kWebTextCodeEnter, {}, true);
        Frames();
        EXPECT_EQ(ImGui::GetActiveID(), 0u);
        EXPECT_FALSE(sink.HasFocus());
        EXPECT_EQ(TextOf(_fields[3]), "ab");
    }

    TEST_F(ImGuiSoftKeyboardFieldTest, ACompositionIsNotTypedUntilItIsCommitted) {
        ImGuiWebTextSink sink;
        ClickField(3);
        Frames();
        RouteWebTextEvent(sink, kWebTextCodeComposition, "ни", true);
        Frames();
        EXPECT_EQ(TextOf(_fields[3]), "");
        RouteWebTextEvent(sink, kWebTextCodeComposition, "", true);
        RouteWebTextEvent(sink, kWebTextCodeText, "ни", true);
        Frames();
        EXPECT_EQ(TextOf(_fields[3]), "ни");
    }

    TEST_F(ImGuiSoftKeyboardFieldTest, AClosedKeyboardIsAskedForOnceAndLeavesTheTextAlone) {
        ImGuiWebTextSink sink;
        ClickField(3);
        Frames();
        RouteWebTextEvent(sink, kWebTextCodeText, "ab", true);
        Frames();
        EXPECT_FALSE(sink.TakeClosed());
        RouteWebTextEvent(sink, kWebTextCodeClosed, {}, true);
        EXPECT_TRUE(sink.TakeClosed());
        EXPECT_FALSE(sink.TakeClosed());
        ImGui::ClearActiveID();
        Frames();
        EXPECT_FALSE(sink.HasFocus());
        EXPECT_EQ(TextOf(_fields[3]), "ab");
    }

    TEST_F(ImGuiSoftKeyboardFieldTest, NothingIsTypedWhenTheKeyboardDoesNotReachTheGame) {
        ImGuiWebTextSink sink;
        ClickField(3);
        Frames();
        RouteWebTextEvent(sink, kWebTextCodeText, "ab", false);
        RouteWebTextEvent(sink, kWebTextCodeBackspace, {}, false);
        Frames();
        EXPECT_EQ(TextOf(_fields[3]), "");
        EXPECT_NE(ImGui::GetActiveID(), 0u);
    }

    TEST_F(ImGuiSoftKeyboardFieldTest, AFieldOfTheGameKeepsThePagesInput) {
        ImGuiWebTextSink sink;
        RecordingTextHandler gameField;
        CoreManager::GetUIInput().GetTextInput().Focus(gameField);
        ClickField(3);
        Frames();
        EXPECT_TRUE(ImGui::GetIO().WantTextInput);
        EXPECT_FALSE(sink.HasFocus());
        CoreManager::GetUIInput().GetTextInput().Release(gameField);
    }

}  // namespace BECore::Tests
