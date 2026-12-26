// A plain click at the spot of the one before it reaches the node below: what the viewport marks as a repeat and what the Scene Editor selects for it.

#include <BECore/UI/UICanvasComponent.h>
#include <BECore/ViewportEditorHarness.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <Widgets/Viewport/ViewportEvents.h>

namespace BECore::Tests {

    namespace {

        /// Whether each edit click the viewport sent was a repeat
        class ClickRepeats : public SubscriptionHolder {
        public:
            ClickRepeats() {
                Subscribe<ViewportEditClickEvent, &ClickRepeats::OnClick>(this);
            }

            Vector<bool> repeats;

        private:
            void OnClick(const ViewportEditClickEvent& event) {
                repeats.push_back(event.repeat);
            }
        };

        class ViewportRepeatClickTest : public ViewportEditorHarness {
        protected:
            void SetUp() override {
                ViewportEditorHarness::SetUp();
                ImGui::GetIO().ConfigMacOSXBehaviors = false;
            }

            /// A spot over Bottom, Middle and Top that no handle of their gizmo covers
            ImVec2 Spot() const {
                return At(350.0f, 450.0f);
            }

            void ModifierClick(ImGuiKey modifier, ImVec2 at) {
                ImGui::GetIO().AddKeyEvent(modifier, true);
                Click(at);
                ImGui::GetIO().AddKeyEvent(modifier, false);
                Frames(2);
            }
        };

        TEST_F(ViewportRepeatClickTest, APressWhereTheOneBeforeItWasIsARepeat) {
            const ClickRepeats clicks;

            Click(At(700.0f, 400.0f));
            Click(At(702.0f, 401.0f));
            Click(At(720.0f, 400.0f));
            ModifierClick(ImGuiMod_Shift, At(720.0f, 400.0f));
            Click(At(720.0f, 400.0f));

            const Vector<bool> expected{false, true, false, false, true};
            EXPECT_EQ(clicks.repeats, expected);
        }

        TEST_F(ViewportRepeatClickTest, RepeatedClicksGoDownTheStackAndWrap) {
            for (const char* name : {"Top", "Middle", "Bottom", "Top", "Middle", "Bottom"}) {
                Click(Spot());
                EXPECT_EQ(Selected(), name);
            }
        }

        TEST_F(ViewportRepeatClickTest, AClickElsewhereStartsAtTheTopAgain) {
            Click(Spot());
            Click(Spot());
            ASSERT_EQ(Selected(), "Middle");

            Click(At(640.0f, 140.0f));
            ASSERT_EQ(Selected(), "Aside");
            Click(Spot());

            EXPECT_EQ(Selected(), "Top");
        }

        TEST_F(ViewportRepeatClickTest, ASelectionMadeElsewhereStartsAtTheTopAgain) {
            Click(Spot());
            ASSERT_EQ(Selected(), "Top");
            SelectSceneNodeRequestEvent::Emit(_scenes->GetActiveScene(), Node("Aside"));
            Frames(3);
            ASSERT_EQ(Selected(), "Aside");

            Click(Spot());

            EXPECT_EQ(Selected(), "Top");
        }

        TEST_F(ViewportRepeatClickTest, CtrlAndShiftClicksTakeTheTopmost) {
            Click(Spot());
            Click(Spot());
            ASSERT_EQ(Selected(), "Middle");

            ModifierClick(ImGuiMod_Shift, Spot());
            EXPECT_EQ(Selected(), "Middle Top");
            ModifierClick(ImGuiMod_Ctrl, Spot());
            EXPECT_EQ(Selected(), "Middle");
        }

        TEST_F(ViewportRepeatClickTest, TheCanvasElementOfTheNodeReachedIsSelected) {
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

            for (const char* name : {"Top", "Middle", "Bottom", "Hud"}) {
                Click(Spot());
                EXPECT_EQ(Selected(), name);
            }

            EXPECT_EQ(_editor->ReadSelection().uiName, "Panel");
        }

    }  // namespace

}  // namespace BECore::Tests
