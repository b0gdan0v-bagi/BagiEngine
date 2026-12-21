// The viewport under a finger (ViewportWidgetHarness.h).

#include <BECore/ViewportWidgetHarness.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/PanelAssets/PanelBars.h>
#include <Widgets/Viewport/ViewportEvents.h>

namespace BECore::Tests {

    namespace {

        /// What the viewport sent to the editor and to the game
        class Receiver : public SubscriptionHolder {
        public:
            Receiver() {
                Subscribe<ViewportEditClickEvent, &Receiver::OnClick>(this);
                Subscribe<ViewportBoxSelectEvent, &Receiver::OnBox>(this);
                Subscribe<NodeTransformEditEvent, &Receiver::OnTransform>(this);
                Subscribe<SDLEvents::MouseButtonDownEvent, &Receiver::OnDown>(this);
                Subscribe<SDLEvents::MouseMotionEvent, &Receiver::OnMotion>(this);
            }

            Vector<ViewportEditClickEvent> clicks;
            int boxes = 0;
            int transforms = 0;
            int gameDowns = 0;
            int gameMotions = 0;

        private:
            void OnClick(const ViewportEditClickEvent& click) {
                clicks.push_back(click);
            }
            void OnBox(const ViewportBoxSelectEvent&) {
                ++boxes;
            }
            void OnTransform(const NodeTransformEditEvent&) {
                ++transforms;
            }
            void OnDown(const SDLEvents::MouseButtonDownEvent&) {
                ++gameDowns;
            }
            void OnMotion(const SDLEvents::MouseMotionEvent&) {
                ++gameMotions;
            }
        };

        /// Counts the draws of the viewport's toolbar
        class BarProbe final : public IPanelBar {
        public:
            void DrawBar() override {
                ++draws;
            }

            int draws = 0;
        };

    }  // namespace

    class ViewportTouchWidgetTest : public ViewportWidgetHarness {
    protected:
        Receiver _receiver;
    };

    TEST_F(ViewportTouchWidgetTest, AOneFingerDragPansTheCameraAndSelectsNothing) {
        ASSERT_FALSE(_toolbar.moved);

        FingerDown(_imageCenter);
        FingerMoveTo({_imageCenter.x + 80.0f, _imageCenter.y + 30.0f});
        EXPECT_TRUE(_toolbar.moved);
        FingerUp();

        EXPECT_TRUE(_receiver.clicks.empty());
        EXPECT_EQ(_receiver.boxes, 0) << "no rubber band by touch";
        EXPECT_TRUE(_toolbar.moved);
    }

    TEST_F(ViewportTouchWidgetTest, ATapIsOneEditClickAtTheReleaseAndNoneAtThePress) {
        FingerDown(_imageCenter);
        Frames(3);
        EXPECT_TRUE(_receiver.clicks.empty());

        FingerUp();

        ASSERT_EQ(_receiver.clicks.size(), 1u);
        EXPECT_EQ(_receiver.clicks[0].button, 0);
        EXPECT_NEAR(_receiver.clicks[0].x, _imageCenter.x - _imageMin.x, 1.0f);
        EXPECT_NEAR(_receiver.clicks[0].y, _imageCenter.y - _imageMin.y, 1.0f);
        EXPECT_FALSE(_toolbar.moved);
    }

    TEST_F(ViewportTouchWidgetTest, ATouchPressThatBeganOnTheMoveHandleOfTheGizmoPansNothing) {
        SelectBox();
        Frames(2);
        // The node's middle is (400, 400) of the target, and the image starts at _imageMin of the screen
        const ImVec2 handle{_imageMin.x + 400.0f, _imageMin.y + 400.0f};

        FingerDown(handle);
        FingerMoveTo({handle.x + 60.0f, handle.y});
        FingerUp();

        EXPECT_FALSE(_toolbar.moved) << "the handle's drag is the gizmo's";
        EXPECT_TRUE(_receiver.clicks.empty());
    }

    TEST_F(ViewportTouchWidgetTest, AQuickTapOnTheMoveHandleIsNoEditClick) {
        SelectBox();
        Frames(2);
        const ImVec2 handle{_imageMin.x + 400.0f, _imageMin.y + 400.0f};

        FingerDown(handle);
        FingerUp();

        EXPECT_TRUE(_receiver.clicks.empty());
    }

    TEST_F(ViewportTouchWidgetTest, TheSameDragWithNothingSelectedPansTheCamera) {
        const ImVec2 spot{_imageMin.x + 400.0f, _imageMin.y + 400.0f};

        FingerDown(spot);
        FingerMoveTo({spot.x + 60.0f, spot.y});
        FingerUp();

        EXPECT_TRUE(_toolbar.moved);
    }

    TEST_F(ViewportTouchWidgetTest, TwoFingersApartZoomTheImage) {
        FingerDown(_imageCenter);
        Frames(2);
        const float before = _toolbar.percent;
        ASSERT_GT(before, 0.0f);

        const ImVec2 secondStart{_imageCenter.x + 100.0f, _imageCenter.y};
        Emit(FingerEvent(SDL_EVENT_FINGER_DOWN, kSecond, secondStart));
        Frames(2);
        for (int i = 1; i <= 10; ++i) {
            Emit(FingerEvent(SDL_EVENT_FINGER_MOTION, kSecond, {secondStart.x + 10.0f * static_cast<float>(i), secondStart.y}));
            Frame();
        }

        EXPECT_GT(_toolbar.percent, before + kPercentTolerance);
        Emit(FingerEvent(SDL_EVENT_FINGER_UP, kSecond, secondStart));
        FingerUp();
        EXPECT_TRUE(_receiver.clicks.empty()) << "a pinch is no tap";
    }

    TEST_F(ViewportTouchWidgetTest, AMouseClickStillGoesAtThePress) {
        ImGuiIO& io = ImGui::GetIO();
        io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
        io.AddMousePosEvent(_imageCenter.x, _imageCenter.y);
        Drain();
        Frames(2);
        io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        Drain();

        EXPECT_EQ(_receiver.clicks.size(), 1u);
        io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        Drain();
        EXPECT_EQ(_receiver.clicks.size(), 1u);
    }

    TEST_F(ViewportTouchWidgetTest, ATouchDragInThePlayModeReachesTheGameAndMovesNoCamera) {
        CoreManager::GetPlaySession().Reset();
        _toolbar.mode = ViewportInputMode::Play;
        Frames(2);

        FingerDown(_imageCenter);
        FingerMoveTo({_imageCenter.x + 60.0f, _imageCenter.y + 20.0f});
        FingerUp();

        EXPECT_EQ(_receiver.gameDowns, 1);
        EXPECT_GT(_receiver.gameMotions, 0);
        EXPECT_FALSE(_toolbar.moved);
        EXPECT_TRUE(_receiver.clicks.empty());
    }

}  // namespace BECore::Tests
