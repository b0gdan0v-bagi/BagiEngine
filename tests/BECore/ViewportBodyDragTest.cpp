// A node moved by its body under the Move tool: what a press on it takes, when the click goes at the press and when at the release, and that a press that did not move changes nothing.

#include <BECore/UI/UICanvasComponent.h>
#include <BECore/ViewportEditorHarness.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Viewport/ViewportEvents.h>

namespace BECore::Tests {

    namespace {

        /// The edit clicks the viewport sent and the drags of its node gizmo
        class BodyDragEvents : public SubscriptionHolder {
        public:
            BodyDragEvents() {
                Subscribe<ViewportEditClickEvent, &BodyDragEvents::OnClick>(this);
                Subscribe<NodeTransformEditEvent, &BodyDragEvents::OnDrag>(this);
            }

            int clicks = 0;
            Vector<NodeTransformEditPhase> phases;

        private:
            void OnClick(const ViewportEditClickEvent&) {
                ++clicks;
            }
            void OnDrag(const NodeTransformEditEvent& event) {
                phases.push_back(event.phase);
            }
        };

        class ViewportBodyDragTest : public ViewportEditorHarness {
        protected:
            void SetUp() override {
                ViewportEditorHarness::SetUp();
                ImGui::GetIO().ConfigMacOSXBehaviors = false;
            }

            /// A spot over Bottom, Middle and Top that no handle of their gizmo covers
            ImVec2 Spot() const {
                return At(350.0f, 450.0f);
            }
            /// Where the move handle of the three sits
            ImVec2 Center() const {
                return At(400.0f, 400.0f);
            }

            /// The left button down at @p at; the selection it makes has come back to the viewport when this returns
            void PressAt(ImVec2 at) {
                MouseMoveTo(at);
                MouseButton(true);
            }

            void MoveBy(float x, float y) {
                const ImVec2 from = ImGui::GetIO().MousePos;
                MouseMoveTo({from.x + x, from.y + y});
            }

            void ShiftClick(ImVec2 at) {
                ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
                Click(at);
                ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
                Frames(2);
            }

            void ExpectAt(const char* name, float x, float y) const {
                const Vec2 position = PositionOf(name);
                EXPECT_NEAR(position.x, x, kTolerance) << name;
                EXPECT_NEAR(position.y, y, kTolerance) << name;
            }

            static size_t Steps() {
                return CoreManager::GetSceneEditHistory().GetSteps().GetStepCount();
            }

            void Undo() {
                EditorCommandEvent::Emit(EditorCommandIds::kEditUndo);
                Frames(2);
            }

            static constexpr float kTolerance = 0.5f;

            BodyDragEvents _events;
        };

        TEST_F(ViewportBodyDragTest, APressOnAnUnselectedNodeSelectsItAtOnceAndMovingDragsIt) {
            PressAt(Spot());
            EXPECT_EQ(Selected(), "Top");
            EXPECT_EQ(_events.clicks, 1);

            MoveBy(60.0f, 30.0f);
            ExpectAt("Top", 400.0f, 370.0f);
            MoveBy(-20.0f, 0.0f);
            MouseButton(false);

            ExpectAt("Top", 380.0f, 370.0f);
            ExpectAt("Middle", 320.0f, 320.0f);
            EXPECT_EQ(Steps(), 1u);
            EXPECT_EQ(_events.clicks, 1);
        }

        TEST_F(ViewportBodyDragTest, APressOnTheSelectionDragsAllOfItAsOneStep) {
            Click(At(640.0f, 140.0f));
            ShiftClick(Spot());
            ASSERT_EQ(Selected(), "Aside Top");
            _events.clicks = 0;

            PressAt(Spot());
            MoveBy(0.0f, -40.0f);
            MouseButton(false);

            ExpectAt("Top", 340.0f, 300.0f);
            ExpectAt("Aside", 600.0f, 60.0f);
            EXPECT_EQ(Selected(), "Aside Top");
            EXPECT_EQ(_events.clicks, 0);
            Undo();
            ExpectAt("Top", 340.0f, 340.0f);
            ExpectAt("Aside", 600.0f, 100.0f);
            EXPECT_EQ(Steps(), 1u);
        }

        TEST_F(ViewportBodyDragTest, APressOnTheSelectionThatDidNotMoveIsAClickAtTheRelease) {
            Click(At(640.0f, 140.0f));
            ShiftClick(Spot());
            _events.clicks = 0;

            PressAt(Spot());
            EXPECT_EQ(_events.clicks, 0);
            EXPECT_EQ(Selected(), "Aside Top");
            MouseButton(false);

            EXPECT_EQ(_events.clicks, 1);
            EXPECT_EQ(Selected(), "Top");
            EXPECT_EQ(Steps(), 0u);
        }

        TEST_F(ViewportBodyDragTest, ANodeReachedByRepeatedClicksIsDraggedNotTheOneOverIt) {
            Click(Spot());
            Click(Spot());
            ASSERT_EQ(Selected(), "Middle");

            PressAt(Spot());
            MoveBy(30.0f, 0.0f);
            MouseButton(false);

            ExpectAt("Middle", 350.0f, 320.0f);
            ExpectAt("Top", 340.0f, 340.0f);
        }

        TEST_F(ViewportBodyDragTest, RepeatedClicksOnTheMoveHandleGoDownTheStack) {
            for (const char* name : {"Top", "Middle", "Bottom", "Top"}) {
                Click(Center());
                EXPECT_EQ(Selected(), name);
            }
            EXPECT_EQ(Steps(), 0u);
        }

        TEST_F(ViewportBodyDragTest, APressThatDidNotMoveChangesNothingWithThePositionSnapOn) {
            _toolbar.gizmo.snap.position = true;
            _toolbar.gizmo.snap.positionStep = 64.0f;  // no node stands on a multiple of it
            Click(Spot());
            _events.phases.clear();

            Click(Center());  // on the move handle
            Click(Spot());    // on the body

            ExpectAt("Top", 340.0f, 340.0f);
            ExpectAt("Middle", 320.0f, 320.0f);
            ExpectAt("Bottom", 300.0f, 300.0f);
            EXPECT_EQ(Steps(), 0u);
            EXPECT_EQ(eastl::count(_events.phases.begin(), _events.phases.end(), NodeTransformEditPhase::Change), 0);
        }

        TEST_F(ViewportBodyDragTest, EscapeGivesTheNodeBackAndAPressItDroppedIsNoClick) {
            Click(Spot());
            _events.clicks = 0;
            PressAt(Spot());
            MoveBy(50.0f, 0.0f);
            ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
            Frames(2);
            ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
            MoveBy(20.0f, 0.0f);
            MouseButton(false);
            ExpectAt("Top", 340.0f, 340.0f);
            EXPECT_EQ(Steps(), 0u);

            PressAt(Spot());
            ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
            Frames(2);
            ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
            MouseButton(false);
            EXPECT_EQ(_events.clicks, 0);
        }

        TEST_F(ViewportBodyDragTest, ALockedNodeAnotherToolAndAPressWithCtrlDragNothing) {
            PressAt(At(140.0f, 140.0f));
            MoveBy(50.0f, 0.0f);
            MouseButton(false);
            EXPECT_EQ(Selected(), "Locked");
            ExpectAt("Locked", 100.0f, 100.0f);

            _toolbar.gizmo.tool = Gizmo::Tool::Rotate;
            PressAt(Spot());
            MoveBy(50.0f, 0.0f);
            MouseButton(false);
            ExpectAt("Top", 340.0f, 340.0f);

            _toolbar.gizmo.tool = Gizmo::Tool::Translate;
            ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
            PressAt(At(620.0f, 120.0f));
            MoveBy(50.0f, 0.0f);
            MouseButton(false);
            ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
            ExpectAt("Aside", 600.0f, 100.0f);
            EXPECT_EQ(Steps(), 0u);
        }

        TEST_F(ViewportBodyDragTest, ADragFromEmptyGroundIsARubberBandThatMovesNothing) {
            PressAt(At(250.0f, 250.0f));
            MoveBy(200.0f, 200.0f);
            MouseButton(false);
            Frames(2);

            EXPECT_EQ(Selected(), "Bottom Middle Top Hud");  // the canvas reaches over the whole view
            ExpectAt("Top", 340.0f, 340.0f);
            EXPECT_TRUE(_events.phases.empty());
        }

        TEST_F(ViewportBodyDragTest, AFingerOnTheBodyOfTheSelectionPansAndDoesNotDrag) {
            Click(Spot());

            FingerDown(Spot());
            FingerMoveTo({Spot().x + 80.0f, Spot().y});
            FingerUp();

            EXPECT_TRUE(_toolbar.moved);
            ExpectAt("Top", 340.0f, 340.0f);
            EXPECT_EQ(Steps(), 0u);
        }

        TEST_F(ViewportBodyDragTest, AStillPressOnTheBodyOfASelectedElementClicksOnToTheNodeBelow) {
            Node("Hud")->SetLayer(1);
            const IntrusivePtr<UICanvasComponent> canvas = Node("Hud")->GetComponent<UICanvasComponent>();
            ASSERT_TRUE(canvas);
            const IntrusivePtr<UIElement> panel = canvas->GetRoot().AddChild("Panel"_intern);
            panel->style.rect.x = UILength::Px(300.0f);
            panel->style.rect.y = UILength::Px(300.0f);
            panel->style.rect.width = UILength::Px(200.0f);
            panel->style.rect.height = UILength::Px(200.0f);
            panel->color = Color{10, 20, 30, 255};
            canvas->Invalidate();
            Frames(2);
            Click(Spot());
            ASSERT_EQ(Selected(), "Hud");

            PressAt(Spot());
            EXPECT_EQ(Selected(), "Hud");
            MouseButton(false);
            Frames(2);

            EXPECT_EQ(Selected(), "Top");
            EXPECT_EQ(panel->style.rect.x, UILength::Px(300.0f));
        }

    }  // namespace

}  // namespace BECore::Tests
