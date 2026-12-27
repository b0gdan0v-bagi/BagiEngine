// A drag that loses its pointer: with the window's focus ImGui reports no mouse position and every button up in the same frame.

#include <BECore/UI/UICanvasComponent.h>
#include <BECore/ViewportEditorHarness.h>
#include <Common/Require.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Viewport/ViewportEvents.h>

namespace BECore::Tests {

    namespace {

        /// What the viewport told: the edit clicks, the rubber bands and the phases of the node and element drags
        class InterruptedEvents : public SubscriptionHolder {
        public:
            InterruptedEvents() {
                Subscribe<ViewportEditClickEvent, &InterruptedEvents::OnClick>(this);
                Subscribe<ViewportBoxSelectEvent, &InterruptedEvents::OnBox>(this);
                Subscribe<NodeTransformEditEvent, &InterruptedEvents::OnNodeDrag>(this);
                Subscribe<UIRectDragEvent, &InterruptedEvents::OnRectDrag>(this);
            }

            int clicks = 0;
            int boxes = 0;
            Vector<NodeTransformEditPhase> nodePhases;
            Vector<UIRectDragPhase> rectPhases;

        private:
            void OnClick(const ViewportEditClickEvent&) {
                ++clicks;
            }
            void OnBox(const ViewportBoxSelectEvent&) {
                ++boxes;
            }
            void OnNodeDrag(const NodeTransformEditEvent& event) {
                nodePhases.push_back(event.phase);
            }
            void OnRectDrag(const UIRectDragEvent& event) {
                rectPhases.push_back(event.phase);
            }
        };

        class ViewportDragFocusTest : public ViewportEditorHarness {
        protected:
            /// A spot over Bottom, Middle and Top that no handle of their gizmo covers
            ImVec2 Spot() const {
                return At(350.0f, 450.0f);
            }

            /// Where the move handle of the three sits
            ImVec2 Center() const {
                return At(400.0f, 400.0f);
            }

            void PressAt(ImVec2 at) {
                MouseMoveTo(at);
                MouseButton(true);
            }

            void MoveBy(float x, float y) {
                const ImVec2 from = ImGui::GetIO().MousePos;
                MouseMoveTo({from.x + x, from.y + y});
            }

            void LoseFocus() {
                ImGui::GetIO().AddFocusEvent(false);
                Drain();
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

            UIElement& Panel() const {
                return Require(Require(Node("Hud")->GetComponent<UICanvasComponent>()).GetRoot().FindByName("Panel"_intern));
            }

            /// An element over the three nodes, selected as a click on it selects it
            void SelectPanel() {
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
            }

            static constexpr float kTolerance = 0.5f;

            InterruptedEvents _events;
        };

        TEST_F(ViewportDragFocusTest, AReleaseEndsABodyDragWithOneStep) {
            PressAt(Spot());
            MoveBy(60.0f, 30.0f);
            MouseButton(false);

            ExpectAt("Top", 400.0f, 370.0f);
            EXPECT_EQ(Steps(), 1u);
        }

        TEST_F(ViewportDragFocusTest, ABodyDragThatLosesThePointerKeepsTheNodeWhereItWasDragged) {
            PressAt(Spot());
            MoveBy(60.0f, 30.0f);
            LoseFocus();

            ExpectAt("Top", 400.0f, 370.0f);
            EXPECT_EQ(Back(_events.nodePhases), NodeTransformEditPhase::Commit);
            EXPECT_EQ(Steps(), 1u);
            Undo();
            ExpectAt("Top", 340.0f, 340.0f);
        }

        TEST_F(ViewportDragFocusTest, AnElementDragThatLosesThePointerKeepsTheLastRect) {
            ASSERT_NO_FATAL_FAILURE(SelectPanel());
            const UIRectSpec loaded = Panel().style.rect;
            PressAt(Spot());
            MoveBy(60.0f, 30.0f);
            const UIRectSpec dragged = Panel().style.rect;
            ASSERT_NE(dragged, loaded);
            LoseFocus();

            EXPECT_EQ(Panel().style.rect, dragged);
            EXPECT_EQ(Back(_events.rectPhases), UIRectDragPhase::Commit);
            EXPECT_EQ(Steps(), 1u);
            Undo();
            EXPECT_EQ(Panel().style.rect, loaded);
        }

        TEST_F(ViewportDragFocusTest, ARubberBandThatLosesThePointerSelectsNothing) {
            PressAt(At(250.0f, 250.0f));
            MoveBy(200.0f, 200.0f);
            LoseFocus();

            EXPECT_EQ(_events.boxes, 0);
            EXPECT_EQ(Selected(), "");
        }

        TEST_F(ViewportDragFocusTest, ABodyPressThatLosesThePointerWithoutMovingIsNoClickAndNoDrag) {
            Click(Spot());
            _events.clicks = 0;
            PressAt(Spot());
            LoseFocus();

            EXPECT_EQ(_events.clicks, 0);
            EXPECT_EQ(Selected(), "Top");
            EXPECT_TRUE(_events.nodePhases.empty());
            ExpectAt("Top", 340.0f, 340.0f);
            EXPECT_EQ(Steps(), 0u);
        }

        TEST_F(ViewportDragFocusTest, AHandlePressThatLosesThePointerWithoutMovingIsNoClick) {
            Click(Center());
            _events.clicks = 0;
            PressAt(Center());  // on the move handle, and a repeat of the click before
            LoseFocus();

            EXPECT_EQ(_events.clicks, 0);
            EXPECT_EQ(Selected(), "Top");
            EXPECT_EQ(Back(_events.nodePhases), NodeTransformEditPhase::Cancel);
            EXPECT_EQ(Steps(), 0u);
        }

        TEST_F(ViewportDragFocusTest, AnElementPressThatLosesThePointerWithoutMovingIsNoClick) {
            ASSERT_NO_FATAL_FAILURE(SelectPanel());
            _events.clicks = 0;
            PressAt(Spot());
            LoseFocus();

            EXPECT_EQ(_events.clicks, 0);
            EXPECT_EQ(Selected(), "Hud");
            EXPECT_EQ(Back(_events.rectPhases), UIRectDragPhase::Cancel);
            EXPECT_EQ(Steps(), 0u);
        }

    }  // namespace

}  // namespace BECore::Tests
