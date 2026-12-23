// The touch adapter of ImGuiWidget in an ImGui context with no backend: events go through ImGui's own input queue (which trickles one change per frame), and
// the adapter is stepped right after NewFrame as the widget does.

#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_mouse.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/ImGuiTouchInput.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{800.0f, 600.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;
        constexpr int kMaxDrainFrames = 30;
        constexpr int kFramesPastADoubleClick = 30;
        constexpr int kRows = 40;
        constexpr ImVec2 kPagePos{20.0f, 20.0f};
        constexpr ImVec2 kPageSize{300.0f, 200.0f};
        /// A finger moves this far in a frame: well under the threshold, so a drag has several steps
        constexpr float kStepUnits = 6.0f;
        constexpr float kMouseDragThreshold = 6.0f;
        constexpr float kScrollTolerance = 0.5f;
        constexpr size_t kFieldSize = 64;
        constexpr int kLinesAbove = 3;
        /// Past kTouchLongPressSeconds at the frame length, the press frame not counted
        constexpr int kHoldFrames = 40;
        constexpr int kPopupFrames = 6;
        constexpr float kPadHeight = 150.0f;
        constexpr const char* kContextPopup = "ctx##touch";
        constexpr ImGuiWindowFlags kPageFlags = ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize;

        class ImGuiTouchInputTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = kDisplaySize;
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
                io.Fonts->AddFontDefault();
                content = [this] { DrawRows(); };
                for (int i = 0; i < kSettleFrames; ++i) {
                    RunFrame();
                }
            }

            void TearDown() override {
                ImGui::DestroyContext();
            }

            void RunFrame() {
                ImGuiIO& io = ImGui::GetIO();
                io.DeltaTime = kFrameSeconds;
                ImGui::NewFrame();
                touch.Update(io);
                content();
                ImGui::Render();
            }

            /// A page of selectable rows: the one window most tests drag
            void DrawRows() {
                ImGui::SetNextWindowPos(kPagePos);
                ImGui::SetNextWindowSize(kPageSize);
                ImGui::Begin("Page", nullptr, kPageFlags);
                for (int i = 0; i < kRows; ++i) {
                    if (ImGui::Selectable(Format("row {}", i).c_str())) {
                        ++rowClicks;
                        lastClickedRow = i;
                    }
                    if (i == 0) {
                        firstRow = Center();
                    }
                }
                pageScrollY = ImGui::GetScrollY();
                ImGui::End();
            }

            static ImVec2 Center() {
                const ImVec2 min = ImGui::GetItemRectMin();
                const ImVec2 max = ImGui::GetItemRectMax();
                return {(min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f};
            }

            [[nodiscard]] static bool QueueEmpty() {
                return ImGui::GetCurrentContext()->InputEventsQueue.Size == 0;
            }

            /// Frames until ImGui has taken the whole queue
            void Drain() {
                for (int frames = 0; !QueueEmpty() && frames < kMaxDrainFrames; ++frames) {
                    RunFrame();
                }
                ASSERT_TRUE(QueueEmpty());
            }

            void Frames(int count) {
                for (int i = 0; i < count; ++i) {
                    RunFrame();
                }
            }

            void FingerDown(ImVec2 at) {
                ImGuiIO& io = ImGui::GetIO();
                io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
                io.AddMousePosEvent(at.x, at.y);
                io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
                Drain();
                finger = at;
            }

            /// Moves the finger to @p to in steps of @p step units, one frame each
            void FingerMoveTo(ImVec2 to, float step = kStepUnits) {
                ImGuiIO& io = ImGui::GetIO();
                const float dx = to.x - finger.x;
                const float dy = to.y - finger.y;
                const float length = std::sqrt(dx * dx + dy * dy);
                const int steps = std::max(1, static_cast<int>(std::ceil(length / step)));
                for (int i = 1; i <= steps; ++i) {
                    const float t = static_cast<float>(i) / static_cast<float>(steps);
                    io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
                    io.AddMousePosEvent(finger.x + dx * t, finger.y + dy * t);
                    Drain();
                }
                finger = to;
            }

            void FingerUp() {
                ImGuiIO& io = ImGui::GetIO();
                io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
                io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
                Drain();
                RunFrame();
            }

            /// A page of long text lines and a row with a context menu at its top, the way the hierarchy and the console have one
            void DrawContextRow() {
                ImGui::SetNextWindowPos(kPagePos);
                ImGui::SetNextWindowSize(kPageSize);
                ImGui::Begin("Page", nullptr, kPageFlags);
                if (ImGui::Selectable("context row")) {
                    ++rowClicks;
                }
                firstRow = Center();
                popupOpen = false;
                if (ImGui::BeginPopupContextItem(kContextPopup)) {
                    popupOpen = true;
                    popupSeen = true;
                    if (ImGui::MenuItem("Action")) {
                        ++menuActivations;
                    }
                    ImGui::EndPopup();
                }
                for (int i = 0; i < kRows; ++i) {
                    ImGui::TextUnformatted("a line of text");
                }
                pageScrollY = ImGui::GetScrollY();
                anyItemHovered = ImGui::IsAnyItemHovered();
                ImGui::End();
            }

            /// One button that asks for a tooltip the way the editor's help texts do
            void DrawTooltipButton() {
                ImGui::SetNextWindowPos(kPagePos);
                ImGui::SetNextWindowSize(kPageSize);
                ImGui::Begin("Page", nullptr, kPageFlags);
                ImGui::Button("help target");
                firstRow = Center();
                tooltipReady = ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip);
                ImGui::End();
            }

            /// Tree rows the way the hierarchy draws them: the first has a child, the rest are leaves, and a row is chosen through IsTreeRowChosen
            void DrawTreeRows() {
                ImGui::SetNextWindowPos(kPagePos);
                ImGui::SetNextWindowSize(kPageSize);
                ImGui::Begin("Page", nullptr, kPageFlags);
                constexpr ImGuiTreeNodeFlags kRowFlags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanAvailWidth;
                for (int i = 0; i < kRows; ++i) {
                    const bool parent = i == 0;
                    const ImGuiTreeNodeFlags leafFlags = ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
                    const bool open = ImGui::TreeNodeEx(Format("node {}", i).c_str(), parent ? kRowFlags : kRowFlags | leafFlags);
                    if (IsTreeRowChosen()) {
                        ++rowClicks;
                        lastClickedRow = i;
                    }
                    if (i == 0) {
                        firstRow = Center();
                        firstRowArrow = {ImGui::GetItemRectMin().x + ImGui::GetFontSize() * 0.5f, firstRow.y};
                        firstRowOpen = open;
                    }
                    if (open && parent) {
                        ImGui::TreeNodeEx("child", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
                        ImGui::TreePop();
                    }
                }
                pageScrollY = ImGui::GetScrollY();
                ImGui::End();
            }

            /// A pad that uses its own drag (the viewport's image) above rows that would scroll the page; it asks for its press when @c padKeepsPress
            void DrawPadAndRows() {
                ImGui::SetNextWindowPos(kPagePos);
                ImGui::SetNextWindowSize(kPageSize);
                ImGui::Begin("Page", nullptr, kPageFlags);
                ImGui::InvisibleButton("pad", {kPageSize.x - 20.0f, kPadHeight});
                if (padKeepsPress) {
                    ImGuiTouchInput::KeepPress();
                }
                padActive = ImGui::IsItemActive();
                padCenter = Center();
                for (int i = 0; i < kRows; ++i) {
                    ImGui::TextUnformatted("a line of text");
                }
                pageScrollY = ImGui::GetScrollY();
                ImGui::End();
            }

            ImGuiTouchInput touch;
            bool padKeepsPress = true;
            bool padActive = false;
            ImVec2 padCenter{0.0f, 0.0f};
            MoveOnlyFunction<void()> content;
            ImVec2 finger{0.0f, 0.0f};
            ImVec2 firstRow{0.0f, 0.0f};
            ImVec2 firstRowArrow{0.0f, 0.0f};
            bool firstRowOpen = false;
            int rowClicks = 0;
            int lastClickedRow = -1;
            float pageScrollY = 0.0f;
            int menuActivations = 0;
            bool popupOpen = false;
            bool popupSeen = false;
            bool anyItemHovered = false;
            bool tooltipReady = false;
        };

        SDL_Event TouchUp(SDL_MouseID which, Uint8 button = SDL_BUTTON_LEFT) {
            SDL_Event event{};
            event.type = SDL_EVENT_MOUSE_BUTTON_UP;
            event.button.which = which;
            event.button.button = button;
            return event;
        }

    }  // namespace

    TEST_F(ImGuiTouchInputTest, ADragOverAListScrollsByTheTravelOfTheFingerAndClicksNoRow) {
        FingerDown(firstRow);
        FingerMoveTo({firstRow.x, firstRow.y + 60.0f});
        // The list moves with the finger: down is toward the start, but the list is at the start, so drag up
        EXPECT_FLOAT_EQ(pageScrollY, 0.0f);
        FingerUp();

        const ImVec2 start{firstRow.x, firstRow.y + 100.0f};
        FingerDown(start);
        FingerMoveTo({start.x, start.y - 60.0f});
        EXPECT_NEAR(pageScrollY, 60.0f, kScrollTolerance);
        FingerUp();
        EXPECT_EQ(rowClicks, 0);
        EXPECT_NEAR(pageScrollY, 60.0f, kScrollTolerance);
    }

    TEST_F(ImGuiTouchInputTest, ATapOnARowIsAClick) {
        FingerDown(firstRow);
        Frames(2);
        FingerUp();
        EXPECT_EQ(rowClicks, 1);
        EXPECT_EQ(lastClickedRow, 0);
    }

    TEST_F(ImGuiTouchInputTest, ADragFromATreeRowScrollsAndChoosesNoRow) {
        content = [this] { DrawTreeRows(); };
        Frames(2);
        const ImVec2 start{firstRow.x, firstRow.y + 100.0f};
        FingerDown(start);
        FingerMoveTo({start.x, start.y - 60.0f});
        EXPECT_NEAR(pageScrollY, 60.0f, kScrollTolerance);
        FingerUp();
        EXPECT_EQ(rowClicks, 0);
    }

    TEST_F(ImGuiTouchInputTest, ATapOnATreeRowChoosesItOnceAtTheRelease) {
        content = [this] { DrawTreeRows(); };
        Frames(2);
        FingerDown(firstRow);
        Frames(2);
        EXPECT_EQ(rowClicks, 0) << "a finger may still turn into a scroll";
        FingerUp();
        EXPECT_EQ(rowClicks, 1);
    }

    TEST_F(ImGuiTouchInputTest, ATapOnTheArrowOfATreeRowOpensItAndChoosesNothing) {
        content = [this] { DrawTreeRows(); };
        Frames(2);
        ASSERT_FALSE(firstRowOpen);
        FingerDown(firstRowArrow);
        Frames(2);
        FingerUp();
        Frames(2);
        EXPECT_TRUE(firstRowOpen);
        EXPECT_EQ(rowClicks, 0);
    }

    TEST_F(ImGuiTouchInputTest, ARowOpenedByAKeyIsStillChosenByTheNextTap) {
        content = [this] { DrawTreeRows(); };
        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        Frames(2);
        FingerDown(firstRow);
        FingerUp();
        ASSERT_EQ(rowClicks, 1);
        ASSERT_FALSE(firstRowOpen);

        io.AddKeyEvent(ImGuiKey_RightArrow, true);
        Drain();
        io.AddKeyEvent(ImGuiKey_RightArrow, false);
        Drain();
        ASSERT_TRUE(firstRowOpen);

        // Past the double click time, so the tap is no double click that would close the row again
        Frames(kFramesPastADoubleClick);
        FingerDown(firstRow);
        FingerUp();
        EXPECT_EQ(rowClicks, 2) << "the toggle of the key swallowed the tap";
    }

    TEST_F(ImGuiTouchInputTest, AMousePressOnATreeRowChoosesItAtOnce) {
        content = [this] { DrawTreeRows(); };
        Frames(2);
        ImGuiIO& io = ImGui::GetIO();
        io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
        io.AddMousePosEvent(firstRow.x, firstRow.y);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        Drain();
        EXPECT_EQ(rowClicks, 1);
        io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        Drain();
        Frames(2);
        EXPECT_EQ(rowClicks, 1);
    }

    TEST_F(ImGuiTouchInputTest, AMouseDragScrollsNothingAndGivesTheMouseItsThresholdBack) {
        ImGuiIO& io = ImGui::GetIO();
        EXPECT_FLOAT_EQ(io.MouseDragThreshold, kMouseDragThreshold);
        FingerDown(firstRow);
        EXPECT_FLOAT_EQ(io.MouseDragThreshold, kTouchDragThresholdUnits);
        FingerUp();

        io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
        io.AddMousePosEvent(firstRow.x, firstRow.y + 100.0f);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        Drain();
        finger = {firstRow.x, firstRow.y + 100.0f};
        EXPECT_FLOAT_EQ(io.MouseDragThreshold, kMouseDragThreshold);
        for (int i = 1; i <= 10; ++i) {
            io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
            io.AddMousePosEvent(finger.x, finger.y - kStepUnits * static_cast<float>(i));
            Drain();
        }
        EXPECT_FLOAT_EQ(pageScrollY, 0.0f);
        EXPECT_EQ(touch.GetPhase(), TouchPhase::Idle);
    }

    TEST_F(ImGuiTouchInputTest, AWindowMovesByItsTitleBarOnlyWhileTheSourceIsAFinger) {
        ImGuiIO& io = ImGui::GetIO();
        io.ConfigWindowsMoveFromTitleBarOnly = false;
        FingerDown(firstRow);
        EXPECT_TRUE(io.ConfigWindowsMoveFromTitleBarOnly);
        FingerUp();
        io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
        // ImGui drops a position event that does not move the pointer
        io.AddMousePosEvent(firstRow.x + 1.0f, firstRow.y);
        Drain();
        EXPECT_FALSE(io.ConfigWindowsMoveFromTitleBarOnly);
    }

    TEST_F(ImGuiTouchInputTest, ADragOnTheEmptyAreaOfAMovableWindowScrollsItAndDoesNotMoveIt) {
        ImVec2 pos;
        content = [&] {
            ImGui::SetNextWindowPos(kPagePos, ImGuiCond_Once);
            ImGui::SetNextWindowSize(kPageSize);
            ImGui::Begin("Movable", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize);
            for (int i = 0; i < kRows; ++i) {
                ImGui::TextUnformatted("a line of text");
            }
            pos = ImGui::GetWindowPos();
            pageScrollY = ImGui::GetScrollY();
            ImGui::End();
        };
        Frames(2);
        const ImVec2 body{kPagePos.x + 50.0f, kPagePos.y + 120.0f};
        FingerDown(body);
        FingerMoveTo({body.x, body.y - 50.0f});
        EXPECT_NEAR(pageScrollY, 50.0f, kScrollTolerance);
        EXPECT_FLOAT_EQ(pos.x, kPagePos.x);
        EXPECT_FLOAT_EQ(pos.y, kPagePos.y);
        FingerUp();
    }

    TEST_F(ImGuiTouchInputTest, ADragOnTheTitleBarMovesTheWindowAndScrollsNothing) {
        ImVec2 pos;
        ImVec2 title;
        content = [&] {
            ImGui::SetNextWindowPos(kPagePos, ImGuiCond_Once);
            ImGui::SetNextWindowSize(kPageSize);
            ImGui::Begin("Movable", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize);
            for (int i = 0; i < kRows; ++i) {
                ImGui::TextUnformatted("a line of text");
            }
            pos = ImGui::GetWindowPos();
            title = ImVec2(pos.x + 60.0f, pos.y + ImGui::GetCurrentWindow()->TitleBarHeight * 0.5f);
            pageScrollY = ImGui::GetScrollY();
            ImGui::End();
        };
        Frames(2);
        FingerDown(title);
        FingerMoveTo({title.x + 40.0f, title.y + 40.0f});
        FingerUp();
        EXPECT_GT(pos.x, kPagePos.x + 20.0f);
        EXPECT_GT(pos.y, kPagePos.y + 20.0f);
        EXPECT_FLOAT_EQ(pageScrollY, 0.0f);
    }

    TEST_F(ImGuiTouchInputTest, ADragOnADragFloatEditsItAndScrollsNothing) {
        float value = 0.0f;
        ImVec2 drag;
        content = [&] {
            ImGui::SetNextWindowPos(kPagePos);
            ImGui::SetNextWindowSize(kPageSize);
            ImGui::Begin("Page", nullptr, kPageFlags);
            // Lines above the field: a finger can go up from it, and a page scrolled by mistake would move
            for (int i = 0; i < kLinesAbove; ++i) {
                ImGui::TextUnformatted("a line of text");
            }
            ImGui::DragFloat("##value", &value, 1.0f);
            drag = Center();
            for (int i = 0; i < kRows; ++i) {
                ImGui::TextUnformatted("a line of text");
            }
            pageScrollY = ImGui::GetScrollY();
            ImGui::End();
        };
        Frames(2);
        FingerDown(drag);
        FingerMoveTo({drag.x + 60.0f, drag.y - 30.0f});
        FingerUp();
        EXPECT_GT(value, 0.0f);
        EXPECT_FLOAT_EQ(pageScrollY, 0.0f);
    }

    TEST_F(ImGuiTouchInputTest, AFastFlickOnADragFloatStillEditsIt) {
        float value = 0.0f;
        ImVec2 drag;
        content = [&] {
            ImGui::SetNextWindowPos(kPagePos);
            ImGui::SetNextWindowSize(kPageSize);
            ImGui::Begin("Page", nullptr, kPageFlags);
            // Lines above the field: a finger can go up from it, and a page scrolled by mistake would move
            for (int i = 0; i < kLinesAbove; ++i) {
                ImGui::TextUnformatted("a line of text");
            }
            ImGui::DragFloat("##value", &value, 1.0f);
            drag = Center();
            for (int i = 0; i < kRows; ++i) {
                ImGui::TextUnformatted("a line of text");
            }
            pageScrollY = ImGui::GetScrollY();
            ImGui::End();
        };
        Frames(2);
        FingerDown(drag);
        // The whole travel in one frame: ImGui's drag has not seen the finger move when the adapter decides
        FingerMoveTo({drag.x + 40.0f, drag.y - 40.0f}, 80.0f);
        FingerUp();
        EXPECT_GT(value, 0.0f);
        EXPECT_FLOAT_EQ(pageScrollY, 0.0f);
    }

    TEST_F(ImGuiTouchInputTest, ADragOnTheScrollbarIsImGuisOwnAndTheAdapterAddsNothing) {
        ImVec2 grab;
        content = [&] {
            ImGui::SetNextWindowPos(kPagePos);
            ImGui::SetNextWindowSize(kPageSize);
            ImGui::Begin("Page", nullptr, kPageFlags);
            for (int i = 0; i < kRows; ++i) {
                ImGui::TextUnformatted("a line of text");
            }
            pageScrollY = ImGui::GetScrollY();
            const ImGuiWindow* window = ImGui::GetCurrentWindow();
            grab = {window->InnerRect.Max.x + ImGui::GetStyle().ScrollbarSize * 0.5f, window->InnerRect.Min.y + 12.0f};
            ImGui::End();
        };
        Frames(2);
        constexpr float kTravel = 30.0f;
        FingerDown(grab);
        FingerMoveTo({grab.x, grab.y + kTravel});
        FingerUp();
        // The grab covers a fraction of the track, so the page moves several times the finger's travel; scrolling by the adapter would have moved it back
        EXPECT_GT(pageScrollY, kTravel * 2.0f);
    }

    TEST_F(ImGuiTouchInputTest, ATextFieldKeepsItsPress) {
        char field[kFieldSize] = "text of a field";
        ImVec2 fieldAt;
        content = [&] {
            ImGui::SetNextWindowPos(kPagePos);
            ImGui::SetNextWindowSize(kPageSize);
            ImGui::Begin("Page", nullptr, kPageFlags);
            ImGui::InputText("##field", field, kFieldSize);
            fieldAt = Center();
            for (int i = 0; i < kRows; ++i) {
                ImGui::TextUnformatted("a line of text");
            }
            pageScrollY = ImGui::GetScrollY();
            ImGui::End();
        };
        Frames(2);
        FingerDown({fieldAt.x - 40.0f, fieldAt.y});
        FingerMoveTo({fieldAt.x - 40.0f, fieldAt.y + 60.0f});
        EXPECT_FLOAT_EQ(pageScrollY, 0.0f);
        FingerUp();
        EXPECT_FLOAT_EQ(pageScrollY, 0.0f);
    }

    TEST_F(ImGuiTouchInputTest, ADragOnATreeRowScrollsAndDoesNotToggleItOnTheRelease) {
        bool open = false;
        ImVec2 row;
        content = [&] {
            ImGui::SetNextWindowPos(kPagePos);
            ImGui::SetNextWindowSize(kPageSize);
            ImGui::Begin("Page", nullptr, kPageFlags);
            open = ImGui::TreeNodeEx("node", ImGuiTreeNodeFlags_SpanFullWidth | ImGuiTreeNodeFlags_NoTreePushOnOpen);
            row = Center();
            for (int i = 0; i < kRows; ++i) {
                ImGui::TextUnformatted("a line of text");
            }
            pageScrollY = ImGui::GetScrollY();
            ImGui::End();
        };
        Frames(2);
        const ImVec2 start{row.x + 60.0f, row.y};
        // A tap toggles the row: the test would pass for a row that never opens
        FingerDown(start);
        Frames(2);
        FingerUp();
        Frames(2);
        ASSERT_TRUE(open);
        FingerDown(start);
        Frames(2);
        FingerUp();
        Frames(2);
        ASSERT_FALSE(open);

        FingerDown(start);
        FingerMoveTo({start.x, start.y + 60.0f});
        FingerMoveTo({start.x, start.y - 40.0f});
        FingerUp();
        Frames(2);
        EXPECT_FALSE(open);
        EXPECT_GT(pageScrollY, 0.0f);
    }

    TEST_F(ImGuiTouchInputTest, TheDragGoesToTheInnerChildThatCanScrollAndToItsParentWhenTheChildCannot) {
        float parentScroll = 0.0f;
        float childScroll = 0.0f;
        int childRows = kRows;
        ImVec2 childRowAt;
        content = [&] {
            ImGui::SetNextWindowPos(kPagePos);
            ImGui::SetNextWindowSize(kPageSize);
            ImGui::Begin("Page", nullptr, kPageFlags);
            ImGui::BeginChild("List", ImVec2(0.0f, 100.0f), ImGuiChildFlags_Borders);
            for (int i = 0; i < childRows; ++i) {
                ImGui::TextUnformatted("a line of the list");
                if (i == 0) {
                    childRowAt = Center();
                }
            }
            childScroll = ImGui::GetScrollY();
            ImGui::EndChild();
            for (int i = 0; i < kRows; ++i) {
                ImGui::TextUnformatted("a line of the page");
            }
            parentScroll = ImGui::GetScrollY();
            ImGui::End();
        };
        Frames(3);
        const ImVec2 inChild{childRowAt.x, childRowAt.y + 40.0f};
        FingerDown(inChild);
        FingerMoveTo({inChild.x, inChild.y - 30.0f});
        FingerUp();
        EXPECT_NEAR(childScroll, 30.0f, kScrollTolerance);
        EXPECT_FLOAT_EQ(parentScroll, 0.0f);

        // A child whose content fits cannot scroll: the page under it does
        childRows = 3;
        Frames(3);
        FingerDown(inChild);
        FingerMoveTo({inChild.x, inChild.y - 30.0f});
        FingerUp();
        EXPECT_NEAR(parentScroll, 30.0f, kScrollTolerance);
    }

    TEST_F(ImGuiTouchInputTest, TheWindowStaysLockedWhenTheFingerCrossesIntoAnother) {
        float scrollA = 0.0f;
        float scrollB = 0.0f;
        content = [&] {
            for (const bool second : {false, true}) {
                ImGui::SetNextWindowPos({second ? 340.0f : 20.0f, 20.0f});
                ImGui::SetNextWindowSize(kPageSize);
                ImGui::Begin(second ? "B" : "A", nullptr, kPageFlags);
                for (int i = 0; i < kRows; ++i) {
                    ImGui::TextUnformatted("a line of text");
                }
                (second ? scrollB : scrollA) = ImGui::GetScrollY();
                ImGui::End();
            }
        };
        Frames(2);
        const ImVec2 start{200.0f, 150.0f};
        FingerDown(start);
        FingerMoveTo({start.x, start.y - 20.0f});
        // Over the second window, still dragging up
        FingerMoveTo({400.0f, start.y - 20.0f});
        FingerMoveTo({400.0f, start.y - 50.0f});
        FingerUp();
        EXPECT_NEAR(scrollA, 50.0f, kScrollTolerance);
        EXPECT_FLOAT_EQ(scrollB, 0.0f);
    }

    TEST_F(ImGuiTouchInputTest, AHoldOnAnItemWithAContextMenuOpensItAndTheReleaseClicksNothing) {
        content = [this] { DrawContextRow(); };
        Frames(2);
        FingerDown(firstRow);
        Frames(kHoldFrames);
        Frames(kPopupFrames);
        EXPECT_TRUE(popupOpen);
        FingerUp();
        Frames(kPopupFrames);
        EXPECT_EQ(rowClicks, 0);
        EXPECT_EQ(menuActivations, 0);
        EXPECT_TRUE(popupOpen);
    }

    TEST_F(ImGuiTouchInputTest, AHoldOnAnItemWithNoMenuOpensNothingAndClicksNothing) {
        FingerDown(firstRow);
        Frames(kHoldFrames);
        Frames(kPopupFrames);
        EXPECT_EQ(ImGui::GetCurrentContext()->OpenPopupStack.Size, 0);
        FingerUp();
        Frames(kPopupFrames);
        EXPECT_EQ(rowClicks, 0);
    }

    TEST_F(ImGuiTouchInputTest, AShortPressIsAClickAndOpensNoMenu) {
        content = [this] { DrawContextRow(); };
        Frames(2);
        FingerDown(firstRow);
        Frames(5);
        FingerUp();
        Frames(kPopupFrames);
        EXPECT_EQ(rowClicks, 1);
        EXPECT_FALSE(popupSeen);
    }

    TEST_F(ImGuiTouchInputTest, AHoldThatFirstMovedPastTheThresholdScrollsAndOpensNoMenu) {
        content = [this] { DrawContextRow(); };
        Frames(2);
        FingerDown(firstRow);
        FingerMoveTo({firstRow.x, firstRow.y + 30.0f});
        FingerMoveTo({firstRow.x, firstRow.y + 10.0f});
        Frames(kHoldFrames);
        Frames(kPopupFrames);
        FingerUp();
        EXPECT_FALSE(popupSeen);
        EXPECT_EQ(rowClicks, 0);
    }

    TEST_F(ImGuiTouchInputTest, AMouseRightClickStillOpensTheMenuAndTheAdapterStaysOut) {
        content = [this] { DrawContextRow(); };
        Frames(2);
        ImGuiIO& io = ImGui::GetIO();
        io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
        io.AddMousePosEvent(firstRow.x, firstRow.y);
        io.AddMouseButtonEvent(ImGuiMouseButton_Right, true);
        io.AddMouseButtonEvent(ImGuiMouseButton_Right, false);
        Drain();
        Frames(kPopupFrames);
        EXPECT_TRUE(popupOpen);
        EXPECT_EQ(touch.GetPhase(), TouchPhase::Idle);
    }

    TEST_F(ImGuiTouchInputTest, AfterATouchUpNoItemStaysHoveredAndThePointerIsInvalid) {
        content = [this] { DrawContextRow(); };
        Frames(2);
        ImGuiIO& io = ImGui::GetIO();
        FingerDown(firstRow);
        Frames(3);
        EXPECT_TRUE(anyItemHovered);

        // What the widget does for the SDL event: the backend queues the button up, the adapter the pointer leaving
        io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        ImGuiTouchInput::OnSDLEvent(io, TouchUp(SDL_TOUCH_MOUSEID));
        Drain();
        Frames(2);
        EXPECT_FALSE(anyItemHovered);
        EXPECT_FALSE(ImGui::IsMousePosValid(&io.MousePos));
        EXPECT_EQ(rowClicks, 1);
    }

    TEST_F(ImGuiTouchInputTest, ALiftOfARealMouseOrAnotherButtonQueuesNoMove) {
        ImGuiIO& io = ImGui::GetIO();
        // A pointer that is already away would not be queued again, so the test starts with the finger down
        FingerDown(firstRow);
        ASSERT_TRUE(QueueEmpty());
        ImGuiTouchInput::OnSDLEvent(io, TouchUp(1));
        EXPECT_TRUE(QueueEmpty());
        ImGuiTouchInput::OnSDLEvent(io, TouchUp(SDL_TOUCH_MOUSEID, SDL_BUTTON_RIGHT));
        EXPECT_TRUE(QueueEmpty());
        SDL_Event down = TouchUp(SDL_TOUCH_MOUSEID);
        down.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        ImGuiTouchInput::OnSDLEvent(io, down);
        EXPECT_TRUE(QueueEmpty());
        ImGuiTouchInput::OnSDLEvent(io, TouchUp(SDL_TOUCH_MOUSEID));
        EXPECT_FALSE(QueueEmpty());
    }

    TEST_F(ImGuiTouchInputTest, ATooltipOfTheTouchProfileWaitsForTheLongPressAndThePointerProfileDoesNot) {
        constexpr int kShortHoldFrames = 12;
        constexpr int kLongHoldFrames = 36;
        content = [this] { DrawTooltipButton(); };
        Frames(2);

        ApplyImGuiTheme(ImGui::GetStyle(), 1.0f, ImGuiSizeProfile::Touch);
        Frames(2);
        FingerDown(firstRow);
        Frames(kShortHoldFrames);
        EXPECT_FALSE(tooltipReady) << "0.2 s of a finger is not a long press";
        Frames(kLongHoldFrames - kShortHoldFrames);
        EXPECT_TRUE(tooltipReady) << "0.6 s of a finger is";
        FingerUp();

        ApplyImGuiTheme(ImGui::GetStyle(), 1.0f, ImGuiSizeProfile::Pointer);
        Frames(2);
        FingerDown(firstRow);
        Frames(kShortHoldFrames);
        EXPECT_TRUE(tooltipReady) << "the Pointer style keeps ImGui's short delay";
    }

    TEST_F(ImGuiTouchInputTest, AFingerDragOnAnItemThatKeepsItsPressScrollsNothingAndTheItemStaysActive) {
        content = [this] { DrawPadAndRows(); };
        Frames(2);
        const ImVec2 start{padCenter.x, padCenter.y + 40.0f};

        FingerDown(start);
        FingerMoveTo({start.x, start.y - 60.0f});
        EXPECT_TRUE(padActive);
        EXPECT_FLOAT_EQ(pageScrollY, 0.0f);

        FingerMoveTo({start.x + 30.0f, start.y - 100.0f});
        EXPECT_TRUE(padActive);
        EXPECT_FLOAT_EQ(pageScrollY, 0.0f);
        FingerUp();
        EXPECT_FALSE(padActive);
    }

    TEST_F(ImGuiTouchInputTest, TheSameDragOnAPadThatAsksForNothingIsAScroll) {
        content = [this] { DrawPadAndRows(); };
        padKeepsPress = false;
        Frames(2);
        const ImVec2 start{padCenter.x, padCenter.y + 40.0f};

        FingerDown(start);
        FingerMoveTo({start.x, start.y - 60.0f});

        EXPECT_NEAR(pageScrollY, 60.0f, kScrollTolerance);
    }

    TEST_F(ImGuiTouchInputTest, KeepPressChangesNothingForAMouse) {
        content = [this] { DrawPadAndRows(); };
        Frames(2);
        ImGuiIO& io = ImGui::GetIO();
        io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
        io.AddMousePosEvent(padCenter.x, padCenter.y);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        Drain();
        Frames(2);

        ASSERT_TRUE(padActive);
        EXPECT_EQ(ImGui::GetCurrentContext()->ActiveIdUsingNavDirMask, 0u);
        EXPECT_FALSE(ImGui::GetCurrentContext()->ActiveIdUsingAllKeyboardKeys);
    }

}  // namespace BECore::Tests
