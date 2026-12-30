// A gesture of the editor that something interrupts, over the real ViewportWidget and SceneEditorWidget with a mouse. Whatever interrupts it, the scene worked on
// keeps no half of it: it holds the text the interruption alone would leave, with no step of the gesture, or one finite edit with one step that an undo takes back.

#include <BECore/Control/ControlCall.h>
#include <BECore/DockTabsTestSupport.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlGroup.h>
#include <BECore/Scene/SceneControlPut.h>
#include <BECore/Scene/SceneControlSnapshot.h>
#include <BECore/Scene/SceneControlStructure.h>
#include <BECore/Scene/SceneControlUndo.h>
#include <BECore/Scene/Spatial/Camera3DComponent.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/ViewportEditorHarness.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/RopeComponent.h>
#include <Physics/RopeHandles.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/SceneEditor/SceneSelection.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <Widgets/Viewport/ViewportColliderGizmos.h>
#include <cmath>

namespace BECore::Tests {

    namespace {

        CORE_ENUM(GestureKind, uint8_t, NodeGizmo, Element, ColliderHandle, RopePin, NumberDrag, TypedValue)
        // An undo of a client takes back a step of the number the gesture changes, or, Elsewhere, one of another node. StillRelease: the button goes up with no
        // further move of the pointer
        CORE_ENUM(Interruption, uint8_t, FocusLost, Tab, Closed, NodeRemoved, SceneSwitch, Play, Stop, ClientUndo, ClientUndoThenTab, ClientUndoThenSwitch, ClientUndoStillRelease, ClientUndoElsewhere,
                  ClientUndoElsewhereThenTab, ClientUndoElsewhereStillRelease)
        /// Which of the two the property allows the cell gives
        CORE_ENUM(Kept, uint8_t, Nothing, OneStep)

        struct Cell {
            GestureKind gesture;
            Interruption interruption;
            Kept kept;
        };

        // The cells that no other case holds. The others:
        //   focus lost: ViewportDragFocusTest (node, element), ViewportColliderGizmosTest.ADragThatLosesThePointerCommitsTheLastSize,
        //     RopeEditSessionTest.APinDragThatLosesThePointerCommitsTheLastOffset
        //   a switch of the scene and a client's removal of the node: ViewportGizmosTest.Abort*, ViewportUIGizmosTest.ADragEnds*, ColliderEditSessionTest,
        //     RopeEditSessionTest, SceneEditorUndoTest.ANodeRemovedInTheMiddleOfAnElementDragComesBackWithTheRectOfBeforeTheDrag
        //   Play: SceneEditorUndoTest.APlayInTheMiddleOfADragIsStoppedToTheSceneOfBeforeTheDragWithNoStep (all but the rope pin)
        constexpr Cell kCells[] = {
            {GestureKind::NodeGizmo, Interruption::Tab, Kept::Nothing},
            {GestureKind::NodeGizmo, Interruption::Closed, Kept::Nothing},
            {GestureKind::NodeGizmo, Interruption::Stop, Kept::Nothing},
            {GestureKind::NodeGizmo, Interruption::ClientUndo, Kept::OneStep},
            {GestureKind::NodeGizmo, Interruption::ClientUndoThenTab, Kept::Nothing},
            {GestureKind::NodeGizmo, Interruption::ClientUndoThenSwitch, Kept::Nothing},
            {GestureKind::NodeGizmo, Interruption::ClientUndoElsewhere, Kept::OneStep},
            {GestureKind::NodeGizmo, Interruption::ClientUndoElsewhereThenTab, Kept::Nothing},
            {GestureKind::NodeGizmo, Interruption::ClientUndoStillRelease, Kept::OneStep},
            {GestureKind::NodeGizmo, Interruption::ClientUndoElsewhereStillRelease, Kept::OneStep},
            {GestureKind::Element, Interruption::Tab, Kept::Nothing},
            {GestureKind::Element, Interruption::Closed, Kept::Nothing},
            {GestureKind::Element, Interruption::Stop, Kept::Nothing},
            {GestureKind::Element, Interruption::ClientUndo, Kept::OneStep},
            {GestureKind::Element, Interruption::ClientUndoThenTab, Kept::Nothing},
            {GestureKind::Element, Interruption::ClientUndoThenSwitch, Kept::Nothing},
            {GestureKind::Element, Interruption::ClientUndoElsewhere, Kept::OneStep},
            {GestureKind::Element, Interruption::ClientUndoElsewhereThenTab, Kept::Nothing},
            {GestureKind::Element, Interruption::ClientUndoStillRelease, Kept::OneStep},
            {GestureKind::Element, Interruption::ClientUndoElsewhereStillRelease, Kept::OneStep},
            {GestureKind::ColliderHandle, Interruption::Tab, Kept::Nothing},
            {GestureKind::ColliderHandle, Interruption::Closed, Kept::Nothing},
            {GestureKind::ColliderHandle, Interruption::Stop, Kept::Nothing},
            {GestureKind::ColliderHandle, Interruption::ClientUndo, Kept::OneStep},
            {GestureKind::ColliderHandle, Interruption::ClientUndoThenTab, Kept::Nothing},
            {GestureKind::ColliderHandle, Interruption::ClientUndoThenSwitch, Kept::Nothing},
            {GestureKind::ColliderHandle, Interruption::ClientUndoElsewhere, Kept::OneStep},
            {GestureKind::ColliderHandle, Interruption::ClientUndoElsewhereThenTab, Kept::Nothing},
            {GestureKind::ColliderHandle, Interruption::ClientUndoStillRelease, Kept::OneStep},
            {GestureKind::ColliderHandle, Interruption::ClientUndoElsewhereStillRelease, Kept::OneStep},
            {GestureKind::RopePin, Interruption::Tab, Kept::Nothing},
            {GestureKind::RopePin, Interruption::Closed, Kept::Nothing},
            {GestureKind::RopePin, Interruption::Play, Kept::Nothing},
            {GestureKind::RopePin, Interruption::Stop, Kept::Nothing},
            {GestureKind::RopePin, Interruption::ClientUndo, Kept::OneStep},
            {GestureKind::RopePin, Interruption::ClientUndoThenTab, Kept::Nothing},
            {GestureKind::RopePin, Interruption::ClientUndoThenSwitch, Kept::Nothing},
            {GestureKind::RopePin, Interruption::ClientUndoElsewhere, Kept::OneStep},
            {GestureKind::RopePin, Interruption::ClientUndoElsewhereThenTab, Kept::Nothing},
            {GestureKind::RopePin, Interruption::ClientUndoStillRelease, Kept::OneStep},
            {GestureKind::RopePin, Interruption::ClientUndoElsewhereStillRelease, Kept::OneStep},
            // A field of the inspector is still held over a Stop and goes on in the restored scene, where a drag of the viewport is dropped
            {GestureKind::NumberDrag, Interruption::FocusLost, Kept::OneStep},
            {GestureKind::NumberDrag, Interruption::Tab, Kept::OneStep},
            {GestureKind::NumberDrag, Interruption::Closed, Kept::OneStep},
            {GestureKind::NumberDrag, Interruption::NodeRemoved, Kept::OneStep},
            {GestureKind::NumberDrag, Interruption::SceneSwitch, Kept::Nothing},
            {GestureKind::NumberDrag, Interruption::Play, Kept::OneStep},
            {GestureKind::NumberDrag, Interruption::Stop, Kept::OneStep},
            {GestureKind::NumberDrag, Interruption::ClientUndo, Kept::OneStep},
            {GestureKind::TypedValue, Interruption::FocusLost, Kept::OneStep},
            {GestureKind::TypedValue, Interruption::Tab, Kept::OneStep},
            {GestureKind::TypedValue, Interruption::Closed, Kept::OneStep},
            {GestureKind::TypedValue, Interruption::NodeRemoved, Kept::OneStep},
            {GestureKind::TypedValue, Interruption::SceneSwitch, Kept::Nothing},
            {GestureKind::TypedValue, Interruption::Play, Kept::OneStep},
            {GestureKind::TypedValue, Interruption::Stop, Kept::OneStep},
            {GestureKind::TypedValue, Interruption::ClientUndo, Kept::OneStep},
        };

        /// Box, Walls, the pin of Cord and the element Panel lie apart, so a press meets one of them alone
        constexpr const char* kGestureScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Box"><components>
      <component type="TransformComponent" x="100" y="100"/><component type="RectComponent" width="100" height="100"/><component type="QuadRendererComponent"/>
    </components></node>
    <node name="Walls"><components>
      <component type="TransformComponent" x="500" y="80"/><component type="RectComponent" width="100" height="60"/><component type="BoxColliderComponent"/>
    </components></node>
    <node name="Cord"><components>
      <component type="TransformComponent" x="600" y="400"/><component type="Camera3DComponent"/><component type="RopeComponent"/>
    </components></node>
    <node name="Hud" layer="1"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Panel" x="100" y="350" width="150" height="100" color="10,20,30,255"/>
          <element type="UIElement" name="Side" x="300" y="500" width="60" height="40" color="40,50,60,255"/>
        </elements>
      </component>
    </components></node>
    <node name="Locked"><components><component type="TransformComponent" x="700" y="500"/></components></node>
  </nodes></scene>
  <scene type="Scene" name="Other"><nodes>
    <node name="Box"><components><component type="TransformComponent" x="300" y="300"/></components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr const char* kBehindViewport = "Behind the viewport";
        constexpr const char* kBehindEditor = "Behind the editor";
        /// A window of nothing, where a click leaves a field
        constexpr const char* kAside = "Aside";
        constexpr ImVec2 kViewportSize{800.0f, 600.0f};
        /// Tall enough for the whole card of a component under the hierarchy
        constexpr ImVec2 kDisplay{1280.0f, 2400.0f};
        constexpr ImVec2 kEditorSize{460.0f, 2400.0f};
        constexpr ImVec2 kAsidePosition{0.0f, 640.0f};
        constexpr ImVec2 kAsideSize{200.0f, 80.0f};
        /// Long enough for the next press not to be the second of a double click, which would open a number field for typing
        constexpr int kFramesBetweenClicks = 40;
        constexpr ImVec2 kDragBy{60.0f, 30.0f};
        /// What the hand goes on by after the interruption, while the button is still down
        constexpr ImVec2 kMoveOnBy{20.0f, 15.0f};
        constexpr ImVec2 kOnBox{150.0f, 150.0f};
        constexpr ImVec2 kOnWalls{550.0f, 110.0f};
        constexpr ImVec2 kOnPanel{175.0f, 400.0f};

        class GestureInterruptionTest : public ViewportEditorHarness, public ::testing::WithParamInterface<Cell> {
        protected:
            [[nodiscard]] const char* ScenesXml() const override {
                return kGestureScenesXml;
            }

            [[nodiscard]] ImGuiCond WindowPlacement() const override {
                return ImGuiCond_Once;
            }

            void SetUp() override {
                ViewportEditorHarness::SetUp();
                _main = _scenes->GetActiveScene();
                RopePin pin;
                pin.node = "Cord";
                pin.offset = {0.0f, 0.0f, -10.0f};
                Require(Node("Cord")->GetComponent<RopeComponent>()).SetEnd(pin);
                const auto active = [this] { return _scenes ? _scenes->GetActiveScene() : nullptr; };
                RegisterSceneStructureControl(_service, active, [] { return true; }, CoreManager::GetSceneEditHistory());
                RegisterSceneUndoControl(_service, active, CoreManager::GetSceneEditHistory());
                RegisterSceneControl(_service, active);
                RegisterSceneGroupControl(_service, active, CoreManager::GetSceneEditHistory());

                ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
                ImGui::GetIO().ConfigMacOSXBehaviors = false;  // ImGuiMod_Ctrl of a key event stays Ctrl on every platform
                ImGui::GetIO().DisplaySize = kDisplay;
                DockAsTabs(kViewport, kBehindViewport, kViewportSize);
                DockAsTabs(kSceneEditorWindowName, kBehindEditor, kEditorSize, kEditorWindowPos);
                Frames(3);
                ImGui::SetWindowFocus(kViewport);
                ImGui::SetWindowFocus(kSceneEditorWindowName);
                Frames(3);
                const ImGuiWindow* const window = ImGui::FindWindowByName(kViewport);
                ASSERT_NE(window, nullptr);
                ASSERT_TRUE(window->DockTabIsVisible);
                _imageMin = window->ContentRegionRect.Min;
                _index.Arm(*ImGui::GetCurrentContext());
            }

            void TearDown() override {
                // While the scenes and the widgets are there: a Stop puts the scenes back
                CoreManager::GetPlaySession().Stop();
                _index.Disarm();
                // The undo control gave the program's history a source that reads this case's service
                CoreManager::GetSceneEditHistory().SetAuthorSource({});
                ViewportEditorHarness::TearDown();
            }

            void UpdateOtherWidgets() override {
                ViewportEditorHarness::UpdateOtherWidgets();
                for (const char* const name : {kBehindViewport, kBehindEditor}) {
                    ImGui::Begin(name);
                    ImGui::End();
                }
                ImGui::SetNextWindowPos(kAsidePosition);
                ImGui::SetNextWindowSize(kAsideSize);
                ImGui::Begin(kAside);
                ImGui::End();
            }

            [[nodiscard]] String SceneText() const {
                return AuthoredNodesText(_main->GetRootNode());
            }

            [[nodiscard]] String OtherText() const {
                return AuthoredNodesText(Require(_scenes->GetSceneByName("Other"_intern)).GetRootNode());
            }

            [[nodiscard]] static size_t Position() {
                return CoreManager::GetSceneEditHistory().GetSteps().GetPosition();
            }

            [[nodiscard]] bool IsDirty() const {
                return CoreManager::GetSceneEditHistory().IsDirty(*_main);
            }

            [[nodiscard]] UIElement& Panel() const {
                return Require(Require(Node("Hud")->GetComponent<UICanvasComponent>()).GetRoot().FindByName("Panel"_intern));
            }

            [[nodiscard]] RopeComponent& Rope() const {
                return Require(Node("Cord")->GetComponent<RopeComponent>());
            }

            [[nodiscard]] BoxColliderComponent& Collider() const {
                return Require(Node("Walls")->GetComponent<BoxColliderComponent>());
            }

            [[nodiscard]] static bool IsOfInspector(GestureKind gesture) {
                return gesture == GestureKind::NumberDrag || gesture == GestureKind::TypedValue;
            }

            /// The visible item of the last frame with @p label as its label, as the part before `##`, or as the name a field has on its left
            void FindItem(StringView label, ImVec2& center) const {
                const String named = "##{}##"_format(label);
                for (const ImGuiItemRecord& item : _index.Items()) {
                    const StringView text = item.label;
                    // A card's header has its icon ahead of the label
                    if (item.visible && (item.MatchesLabel(label) || text.starts_with(named) || (label.find("##") != StringView::npos && text.find(label) != StringView::npos))) {
                        center = {item.CenterX(), item.CenterY()};
                        return;
                    }
                }
                FAIL() << "no item " << String(label.data(), label.size()).c_str();
            }

            void ClickAt(ImVec2 point) {
                MouseMoveTo(point);
                MouseButton(true);
                MouseButton(false);
                Frames(2);
            }

            /// Selects what the gesture is made on and chooses the tool
            void Prepare(GestureKind gesture) {
                switch (gesture) {
                    case GestureKind::NodeGizmo:
                        Click(At(kOnBox.x, kOnBox.y));
                        ASSERT_EQ(Selected(), "Box");
                        break;
                    case GestureKind::Element:
                        Click(At(kOnPanel.x, kOnPanel.y));
                        ASSERT_EQ(Selected(), "Hud");
                        break;
                    case GestureKind::ColliderHandle:
                        Click(At(kOnWalls.x, kOnWalls.y));
                        ASSERT_EQ(Selected(), "Walls");
                        _toolbar.gizmo.tool = Gizmo::Tool::Collider;
                        Frames(2);
                        break;
                    case GestureKind::NumberDrag:
                    case GestureKind::TypedValue: {
                        Click(At(kOnBox.x, kOnBox.y));
                        ASSERT_EQ(Selected(), "Box");
                        ImVec2 card;
                        ASSERT_NO_FATAL_FAILURE(FindItem("TransformComponent##card", card));
                        ClickAt(card);
                        break;
                    }
                    case GestureKind::RopePin:
                        // A node with no rect is not picked in the viewport
                        _toolbar.gizmo.tool = Gizmo::Tool::Collider;
                        SelectSceneNodeRequestEvent::Emit(_main, Node("Cord"));
                        Frames(3);
                        ASSERT_EQ(Selected(), "Cord");
                        break;
                }
            }

            /// Where a press takes the gesture up as the scene stands now
            void FindGrip(GestureKind gesture, ImVec2& grip) const {
                switch (gesture) {
                    case GestureKind::NodeGizmo: {
                        const Vec2 position = PositionOf("Box");
                        grip = At(position.x + 50.0f, position.y + 50.0f);
                        break;
                    }
                    case GestureKind::Element: {
                        const UIRectSpec& rect = Panel().style.rect;
                        grip = At(rect.x.value + 75.0f, rect.y.value + 50.0f);
                        break;
                    }
                    case GestureKind::ColliderHandle: {
                        const Optional<ColliderOutline> outline = OutlineCollider(Collider());
                        ASSERT_TRUE(outline.has_value());
                        Vec2 right{};
                        for (const ColliderHandle& handle : outline->handles) {
                            if (handle.position.x > right.x) {
                                right = handle.position;
                            }
                        }
                        grip = At(right.x, right.y);
                        break;
                    }
                    case GestureKind::RopePin: {
                        String pathBuffer;
                        const auto handles = FindRopeHandles(Rope(), pathBuffer);
                        ASSERT_EQ(handles.size(), 1u);
                        grip = At(handles.front().position.x, handles.front().position.y);
                        break;
                    }
                    case GestureKind::NumberDrag:
                    case GestureKind::TypedValue:
                        // The field of x, the first number of the card; its name, drawn apart, drags the number too
                        ASSERT_NO_FATAL_FAILURE(FindItem("##0", grip));
                        break;
                }
            }

            /// The press and the move of a drag, whose button stays down, or the digits of a value that is not committed
            void Begin(GestureKind gesture, StringView typed) {
                Frames(kFramesBetweenClicks);
                ImVec2 grip;
                ASSERT_NO_FATAL_FAILURE(FindGrip(gesture, grip));
                const String held = SceneText();
                MouseMoveTo(grip);
                if (gesture == GestureKind::TypedValue) {
                    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
                    MouseButton(true);
                    MouseButton(false);
                    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
                    Frames(2);
                    ASSERT_TRUE(ImGui::GetIO().WantTextInput);
                    for (const char character : typed) {
                        ImGui::GetIO().AddInputCharacter(static_cast<unsigned int>(character));
                        Frames(2);
                    }
                } else {
                    MouseButton(true);
                    _pointerAt = {grip.x + kDragBy.x, grip.y + kDragBy.y};
                    MouseMoveTo(_pointerAt);
                }
                ASSERT_NE(SceneText(), held) << "the gesture did not reach the scene";
            }

            /// What a person does next: the hand goes on and lets the button go, or leaves the field
            void Finish(GestureKind gesture) {
                if (gesture == GestureKind::TypedValue) {
                    ClickAt({kAsidePosition.x + kAsideSize.x * 0.5f, kAsidePosition.y + kAsideSize.y * 0.5f});
                } else {
                    _pointerAt = {_pointerAt.x + kMoveOnBy.x, _pointerAt.y + kMoveOnBy.y};
                    MouseMoveTo(_pointerAt);
                    MouseButton(false);
                }
                Frames(3);
            }

            void Release() {
                MouseButton(false);
                Frames(3);
            }

            /// The number the gesture changes
            [[nodiscard]] float Value(GestureKind gesture) const {
                switch (gesture) {
                    case GestureKind::NodeGizmo:
                        return PositionOf("Box").x;
                    case GestureKind::Element:
                        return Panel().style.rect.x.value;
                    case GestureKind::ColliderHandle:
                        return Collider().GetSize().x;
                    case GestureKind::RopePin:
                        return Rope().GetEnd().offset.x;
                    case GestureKind::NumberDrag:
                    case GestureKind::TypedValue:
                        return PositionOf("Box").x;
                }
                return NAN;
            }

            void Play() {
                CoreManager::GetPlaySession().Play(true);
                Frames(3);
                ASSERT_FALSE(CoreManager::GetPlaySession().IsEditing());
            }

            void Stop() {
                CoreManager::GetPlaySession().Stop();
                Frames(3);
                ASSERT_TRUE(CoreManager::GetPlaySession().IsEditing());
            }

            /// A call of a control client, answered with no frame of the editor in between
            void ClientCall(StringView method, StringView params) {
                ControlReply reply;
                _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); });
                _service.Drain();
                ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
            }

            void UndoByClient() {
                const size_t before = Position();
                ClientCall("undo", "{}");
                ASSERT_EQ(Position(), before - 1);
            }

            void Interrupt(GestureKind gesture, Interruption interruption) {
                const char* const name = IsOfInspector(gesture) ? kSceneEditorWindowName : kViewport;
                const ImGuiWindow* const window = ImGui::FindWindowByName(name);
                ASSERT_NE(window, nullptr);
                switch (interruption) {
                    case Interruption::FocusLost:
                        ImGui::GetIO().AddFocusEvent(false);
                        Frames(3);
                        ImGui::GetIO().AddFocusEvent(true);
                        Frames(2);
                        break;
                    case Interruption::Tab:
                        ImGui::SetWindowFocus(IsOfInspector(gesture) ? kBehindEditor : kBehindViewport);
                        Frames(3);
                        ASSERT_FALSE(window->DockTabIsVisible);
                        break;
                    case Interruption::Closed:
                        if (IsOfInspector(gesture)) {
                            EditorCommandEvent::Emit(EditorCommandIds::kViewSceneEditor);
                        } else {
                            EditorCommandEvent::Emit(EditorCommandIds::kViewViewport);
                        }
                        Frames(3);
                        ASSERT_FALSE(window->WasActive);
                        break;
                    case Interruption::NodeRemoved:
                        ClientCall("scene_remove_node", R"({"node":"Box"})");
                        Frames(3);
                        ASSERT_EQ(Node("Box"), nullptr);
                        break;
                    case Interruption::SceneSwitch:
                        _scenes->SetActiveScene("Other"_intern);
                        Frames(3);
                        break;
                    case Interruption::Play:
                        Play();
                        break;
                    case Interruption::Stop:
                        Stop();
                        break;
                    case Interruption::ClientUndo:
                    case Interruption::ClientUndoStillRelease:
                        ASSERT_NO_FATAL_FAILURE(UndoByClient());
                        // A held field has a step of its own, which the undo takes back: ahead of the frames, in which the field writes again. A drag has none,
                        // so the undo takes the step before it, the baseline stays the text of before and what the drag shows on top is its own
                        if (IsOfInspector(gesture)) {
                            _baseline = SceneText();
                        }
                        _steps = Position();
                        Frames(3);
                        break;
                    case Interruption::ClientUndoElsewhere:
                    case Interruption::ClientUndoElsewhereStillRelease:
                        // The baseline stays the text of before: the undo takes back the one step that changed it
                        ASSERT_NO_FATAL_FAILURE(UndoByClient());
                        _steps = Position();
                        Frames(3);
                        break;
                    case Interruption::ClientUndoThenTab:
                        ASSERT_NO_FATAL_FAILURE(Interrupt(gesture, Interruption::ClientUndo));
                        ASSERT_NO_FATAL_FAILURE(Interrupt(gesture, Interruption::Tab));
                        break;
                    case Interruption::ClientUndoThenSwitch:
                        ASSERT_NO_FATAL_FAILURE(Interrupt(gesture, Interruption::ClientUndo));
                        ASSERT_NO_FATAL_FAILURE(Interrupt(gesture, Interruption::SceneSwitch));
                        break;
                    case Interruption::ClientUndoElsewhereThenTab:
                        ASSERT_NO_FATAL_FAILURE(Interrupt(gesture, Interruption::ClientUndoElsewhere));
                        ASSERT_NO_FATAL_FAILURE(Interrupt(gesture, Interruption::Tab));
                        break;
                }
            }

            /// One undo of the person's, which must change the scene
            void Undo() {
                const String held = SceneText();
                EditorCommandEvent::Emit(EditorCommandIds::kEditUndo);
                Frames(3);
                ASSERT_NE(SceneText(), held) << "an empty step";
            }

            ImGuiItemIndex _index;
            Scene* _main = nullptr;
            String _baseline;
            size_t _steps = 0;
            ImVec2 _pointerAt{0.0f, 0.0f};
        };

        TEST_P(GestureInterruptionTest, LeavesNoHalfOfTheGesture) {
            const Cell cell = GetParam();
            const String pristine = SceneText();
            const String other = OtherText();
            const bool still = cell.interruption == Interruption::ClientUndoStillRelease || cell.interruption == Interruption::ClientUndoElsewhereStillRelease;
            const bool undoneByClient = cell.interruption == Interruption::ClientUndo || cell.interruption == Interruption::ClientUndoThenTab ||
                                        cell.interruption == Interruption::ClientUndoThenSwitch || cell.interruption == Interruption::ClientUndoStillRelease;
            const bool elsewhere = cell.interruption == Interruption::ClientUndoElsewhere || cell.interruption == Interruption::ClientUndoElsewhereThenTab ||
                                   cell.interruption == Interruption::ClientUndoElsewhereStillRelease;
            ASSERT_NO_FATAL_FAILURE(Prepare(cell.gesture));
            if (undoneByClient) {
                // The step before the gesture is one of the very number it changes
                ASSERT_NO_FATAL_FAILURE(Begin(cell.gesture, "55"));
                Finish(cell.gesture);
                ASSERT_EQ(Position(), 1u);
            }
            if (elsewhere) {
                ASSERT_TRUE(CoreManager::GetSceneEditHistory().SetNodeLayer(*_main, *Node("Locked"), 3));
                ASSERT_NE(SceneText(), pristine);
            }
            if (cell.interruption == Interruption::Stop) {
                ASSERT_NO_FATAL_FAILURE(Play());
            }

            ASSERT_NO_FATAL_FAILURE(Begin(cell.gesture, "77"));
            // What the scene is to hold with no step of the gesture: its text of before, unless a client's undo leaves another
            _baseline = pristine;
            _steps = 0;
            const float shown = Value(cell.gesture);
            ASSERT_NO_FATAL_FAILURE(Interrupt(cell.gesture, cell.interruption));
            if (still) {
                Release();
                EXPECT_EQ(Value(cell.gesture), shown) << "the release did not keep what the drag showed";
            } else {
                Finish(cell.gesture);
            }
            if (cell.interruption == Interruption::Play) {
                ASSERT_NO_FATAL_FAILURE(Stop());
            }
            if (cell.interruption == Interruption::NodeRemoved) {
                // The removal's own step
                ASSERT_NO_FATAL_FAILURE(Undo());
            }

            if (cell.kept == Kept::OneStep) {
                ASSERT_EQ(Position(), _steps + 1);
                EXPECT_NE(SceneText(), _baseline);
                EXPECT_TRUE(IsDirty());
                EXPECT_TRUE(std::isfinite(Value(cell.gesture)));
                ASSERT_NO_FATAL_FAILURE(Undo());
            }
            ASSERT_EQ(Position(), _steps);
            EXPECT_EQ(SceneText(), _baseline);
            while (Position() > 0) {
                ASSERT_NO_FATAL_FAILURE(Undo());
            }
            EXPECT_EQ(SceneText(), pristine);
            EXPECT_FALSE(IsDirty());
            EXPECT_EQ(OtherText(), other);
        }

        class GestureInterruptionSavedTest : public GestureInterruptionTest {};

        // A save while the field is held writes what it holds, so the switch has nothing of the gesture left to take back
        TEST_F(GestureInterruptionSavedTest, ASwitchOfSceneKeepsWhatWasSavedUnderAHeldField) {
            ASSERT_NO_FATAL_FAILURE(Prepare(GestureKind::TypedValue));
            ASSERT_NO_FATAL_FAILURE(Begin(GestureKind::TypedValue, "77"));
            const String saved = SceneText();
            CoreManager::GetSceneEditHistory().MarkSaved(*_main);
            ASSERT_NO_FATAL_FAILURE(Interrupt(GestureKind::TypedValue, Interruption::SceneSwitch));
            Finish(GestureKind::TypedValue);
            EXPECT_EQ(SceneText(), saved);
            EXPECT_FALSE(IsDirty());
        }

        constexpr float kWrittenFriction = 0.75f;

        // A client writes into what a held drag captured, the dragged field itself too, and may move the history under the drag
        class GestureInterruptionClientWriteTest : public GestureInterruptionTest {
        protected:
            void Set(StringView node, StringView component, StringView path, StringView value) {
                ASSERT_NO_FATAL_FAILURE(ClientCall("scene_set", "{{\"node\":\"{}\",\"component\":\"{}\",\"path\":\"{}\",\"value\":{}}}"_format(node, component, path, value)));
            }

            /// A step of another node, for the client to undo
            void WriteElsewhere() {
                ASSERT_NO_FATAL_FAILURE(Set("Locked", "TransformComponent", "x", "640"));
            }

            void SetFriction() {
                ASSERT_NO_FATAL_FAILURE(Set("Walls", "BoxColliderComponent", "friction", "0.75"));
                ASSERT_FLOAT_EQ(Collider().GetFriction(), kWrittenFriction);
            }

            [[nodiscard]] UIElement& Side() const {
                return Require(Require(Node("Hud")->GetComponent<UICanvasComponent>()).GetRoot().FindByName("Side"_intern));
            }

            /// The friction survives the undo of another step and the end of the drag, which @p hidden takes away from under the pointer
            void CheckColliderWrite(bool hidden) {
                ASSERT_NO_FATAL_FAILURE(Prepare(GestureKind::ColliderHandle));
                const float pressed = Value(GestureKind::ColliderHandle);
                ASSERT_NO_FATAL_FAILURE(Begin(GestureKind::ColliderHandle, {}));
                ASSERT_NO_FATAL_FAILURE(SetFriction());
                ASSERT_NO_FATAL_FAILURE(WriteElsewhere());
                ASSERT_NO_FATAL_FAILURE(UndoByClient());
                EXPECT_FLOAT_EQ(Collider().GetFriction(), kWrittenFriction);
                Frames(3);
                if (hidden) {
                    ASSERT_NO_FATAL_FAILURE(Interrupt(GestureKind::ColliderHandle, Interruption::Tab));
                }
                Finish(GestureKind::ColliderHandle);
                EXPECT_FLOAT_EQ(Collider().GetFriction(), kWrittenFriction);
                EXPECT_EQ(Value(GestureKind::ColliderHandle) == pressed, hidden);
                EXPECT_EQ(Position(), hidden ? 1u : 2u);
            }

            void CheckElementWrite(bool hidden) {
                ASSERT_NO_FATAL_FAILURE(Prepare(GestureKind::Element));
                const float pressed = Value(GestureKind::Element);
                const UIColor side = Side().color;
                const UIColor panel = Panel().color;
                ASSERT_NO_FATAL_FAILURE(Begin(GestureKind::Element, {}));
                ASSERT_NO_FATAL_FAILURE(Set("Hud", "UICanvasComponent", "elements[1].color", "\"200,100,0,255\""));
                ASSERT_NO_FATAL_FAILURE(Set("Hud", "UICanvasComponent", "elements[0].color", "\"0,100,200,255\""));
                const UIColor writtenSide = Side().color;
                const UIColor writtenPanel = Panel().color;
                ASSERT_NE(writtenSide, side);
                ASSERT_NE(writtenPanel, panel);
                ASSERT_NO_FATAL_FAILURE(WriteElsewhere());
                ASSERT_NO_FATAL_FAILURE(UndoByClient());
                EXPECT_EQ(Side().color, writtenSide);
                EXPECT_EQ(Panel().color, writtenPanel);
                Frames(3);
                if (hidden) {
                    ASSERT_NO_FATAL_FAILURE(Interrupt(GestureKind::Element, Interruption::Tab));
                }
                Finish(GestureKind::Element);
                EXPECT_EQ(Side().color, writtenSide);
                EXPECT_EQ(Panel().color, writtenPanel);
                EXPECT_EQ(Value(GestureKind::Element) == pressed, hidden);
                EXPECT_EQ(Position(), hidden ? 2u : 3u);
            }

            /// A write after the undo, under the same drag, which @p end then takes away
            void CheckWriteAfterUndo(Interruption end) {
                ASSERT_TRUE(CoreManager::GetSceneEditHistory().SetNodeLayer(*_main, *Node("Locked"), 3));
                ASSERT_NO_FATAL_FAILURE(Prepare(GestureKind::ColliderHandle));
                const float pressed = Value(GestureKind::ColliderHandle);
                ASSERT_NO_FATAL_FAILURE(Begin(GestureKind::ColliderHandle, {}));
                ASSERT_NO_FATAL_FAILURE(UndoByClient());
                Frames(3);
                ASSERT_NO_FATAL_FAILURE(SetFriction());
                BoxColliderComponent& collider = Collider();
                ASSERT_NO_FATAL_FAILURE(Interrupt(GestureKind::ColliderHandle, end));
                Finish(GestureKind::ColliderHandle);
                EXPECT_FLOAT_EQ(collider.GetFriction(), kWrittenFriction);
                EXPECT_EQ(collider.GetSize().x, pressed);
            }

            /// The font size is a part of the one field `style` that holds the dragged rect. The client writes it under the drag, with @p elsewhere another
            /// node after it, and takes its last write back. @p hidden ends the drag by its tab, else it is released with no further move
            void CheckUndoUnderAWrittenElementDrag(bool elsewhere, bool hidden) {
                const String pristine = SceneText();
                ASSERT_NO_FATAL_FAILURE(Prepare(GestureKind::Element));
                const float fontSize = Panel().style.fontSize;
                const float pressed = Value(GestureKind::Element);
                ASSERT_NO_FATAL_FAILURE(Begin(GestureKind::Element, {}));
                const float shown = Value(GestureKind::Element);
                ASSERT_NO_FATAL_FAILURE(Set("Hud", "UICanvasComponent", "elements[0].fontSize", "30"));
                if (elsewhere) {
                    ASSERT_NO_FATAL_FAILURE(WriteElsewhere());
                }
                ASSERT_NO_FATAL_FAILURE(UndoByClient());
                Frames(3);
                EXPECT_EQ(Value(GestureKind::Element), shown);
                const size_t kept = elsewhere ? 1 : 0;
                if (hidden) {
                    ASSERT_NO_FATAL_FAILURE(Interrupt(GestureKind::Element, Interruption::Tab));
                    Finish(GestureKind::Element);
                    ASSERT_EQ(Position(), kept);
                } else {
                    Release();
                    EXPECT_EQ(Value(GestureKind::Element), shown);
                    ASSERT_EQ(Position(), kept + 1);
                    ASSERT_NO_FATAL_FAILURE(Undo());
                }
                EXPECT_EQ(Value(GestureKind::Element), pressed);
                if (elsewhere) {
                    EXPECT_EQ(Panel().style.fontSize, 30.0f);
                    ASSERT_NO_FATAL_FAILURE(Undo());
                }
                EXPECT_EQ(Panel().style.fontSize, fontSize);
                EXPECT_EQ(SceneText(), pristine);
                EXPECT_FALSE(IsDirty());
            }

            /// A write of @p path of the Box under its gizmo drag, which its tab then takes away, after one more move with @p movesOn
            void CheckAbortedNodeDrag(StringView component, StringView path, StringView value, bool movesOn) {
                const String pristine = SceneText();
                ASSERT_NO_FATAL_FAILURE(Set("Box", component, path, value));
                const String written = SceneText();
                ASSERT_NE(written, pristine);
                ASSERT_NO_FATAL_FAILURE(UndoByClient());
                ASSERT_NO_FATAL_FAILURE(Prepare(GestureKind::NodeGizmo));
                ASSERT_NO_FATAL_FAILURE(Begin(GestureKind::NodeGizmo, {}));
                ASSERT_NO_FATAL_FAILURE(Set("Box", component, path, value));
                if (movesOn) {
                    MouseMoveTo({_pointerAt.x + kMoveOnBy.x, _pointerAt.y + kMoveOnBy.y});
                    Frames(2);
                }
                ASSERT_NO_FATAL_FAILURE(Interrupt(GestureKind::NodeGizmo, Interruption::Tab));
                Finish(GestureKind::NodeGizmo);
                EXPECT_EQ(SceneText(), written);
                ASSERT_EQ(Position(), 1u);
                ASSERT_NO_FATAL_FAILURE(Undo());
                EXPECT_EQ(SceneText(), pristine);
                EXPECT_FALSE(IsDirty());
            }

            /// The client writes the very number a handle of a component drags, and the tab of the viewport takes the drag away
            void CheckAbortedComponentDrag(GestureKind gesture, StringView node, StringView component, StringView path) {
                const String pristine = SceneText();
                ASSERT_NO_FATAL_FAILURE(Prepare(gesture));
                const float pressed = Value(gesture);
                ASSERT_NO_FATAL_FAILURE(Begin(gesture, {}));
                const float shown = Value(gesture);
                ASSERT_NO_FATAL_FAILURE(Set(node, component, path, "7"));
                EXPECT_EQ(Value(gesture), shown);
                ASSERT_NO_FATAL_FAILURE(Interrupt(gesture, Interruption::Tab));
                Finish(gesture);
                EXPECT_EQ(Value(gesture), 7.0f);
                ASSERT_EQ(Position(), 1u);
                ASSERT_NO_FATAL_FAILURE(Undo());
                EXPECT_EQ(Value(gesture), pressed);
                EXPECT_EQ(SceneText(), pristine);
                EXPECT_FALSE(IsDirty());
            }
        };

        // Putting the drag back would bind the history to the other scene, which drops the steps of the one left
        TEST_F(GestureInterruptionClientWriteTest, ASwitchOfSceneByACallUnderADragKeepsTheStepsOfTheSceneLeft) {
            _service.RegisterHandler("test_switch", [this](ControlCall& call) {
                _scenes->SetActiveScene("Other"_intern);
                call.ReplyEmpty();
            });
            ASSERT_NO_FATAL_FAILURE(WriteElsewhere());
            ASSERT_NO_FATAL_FAILURE(Prepare(GestureKind::NodeGizmo));
            ASSERT_NO_FATAL_FAILURE(Begin(GestureKind::NodeGizmo, {}));
            ASSERT_NO_FATAL_FAILURE(ClientCall("test_switch", "{}"));
            EXPECT_TRUE(CoreManager::GetSceneEditHistory().IsBoundTo(*_main));
            EXPECT_EQ(Position(), 1u);
        }

        TEST_F(GestureInterruptionClientWriteTest, AnUndoKeepsTheWriteIntoTheDraggedColliderOfAFinishedDrag) {
            CheckColliderWrite(false);
        }

        TEST_F(GestureInterruptionClientWriteTest, AnUndoKeepsTheWriteIntoTheDraggedColliderOfAHiddenDrag) {
            CheckColliderWrite(true);
        }

        TEST_F(GestureInterruptionClientWriteTest, AnUndoKeepsTheWritesIntoTheCanvasOfAFinishedElementDrag) {
            CheckElementWrite(false);
        }

        TEST_F(GestureInterruptionClientWriteTest, AnUndoKeepsTheWritesIntoTheCanvasOfAHiddenElementDrag) {
            CheckElementWrite(true);
        }

        TEST_F(GestureInterruptionClientWriteTest, AnAbortAfterAnUndoKeepsALaterWrite) {
            CheckWriteAfterUndo(Interruption::Tab);
        }

        TEST_F(GestureInterruptionClientWriteTest, ASwitchOfSceneAfterAnUndoKeepsALaterWrite) {
            CheckWriteAfterUndo(Interruption::SceneSwitch);
        }

        TEST_F(GestureInterruptionClientWriteTest, ARollbackUnderADragTakesBackWhatItsGroupWroteAndLeavesTheDrag) {
            ASSERT_NO_FATAL_FAILURE(Prepare(GestureKind::ColliderHandle));
            const float friction = Collider().GetFriction();
            ASSERT_NO_FATAL_FAILURE(Begin(GestureKind::ColliderHandle, {}));
            const float shown = Value(GestureKind::ColliderHandle);
            ASSERT_NO_FATAL_FAILURE(ClientCall("edit_begin", R"({"label":"Friction"})"));
            ASSERT_NO_FATAL_FAILURE(SetFriction());
            ASSERT_NO_FATAL_FAILURE(ClientCall("edit_rollback", "{}"));
            EXPECT_FLOAT_EQ(Collider().GetFriction(), friction);
            Frames(3);
            Release();
            EXPECT_FLOAT_EQ(Collider().GetFriction(), friction);
            EXPECT_EQ(Value(GestureKind::ColliderHandle), shown);
            EXPECT_EQ(Position(), 1u);
        }

        TEST_F(GestureInterruptionClientWriteTest, AnUndoOfARenameOfTheDraggedElementLeavesItDragged) {
            ASSERT_NO_FATAL_FAILURE(Prepare(GestureKind::Element));
            const float pressed = Value(GestureKind::Element);
            UIElement& panel = Panel();
            ASSERT_NO_FATAL_FAILURE(Set("Hud", "UICanvasComponent", "elements[0].name", "\"Side\""));
            ASSERT_EQ(panel.name, "Side"_intern);
            Frames(2);
            Frames(kFramesBetweenClicks);
            MouseMoveTo(At(kOnPanel.x, kOnPanel.y));
            MouseButton(true);
            MouseMoveTo(At(kOnPanel.x + kDragBy.x, kOnPanel.y + kDragBy.y));
            const float shown = panel.style.rect.x.value;
            ASSERT_NE(shown, pressed);
            ASSERT_NO_FATAL_FAILURE(UndoByClient());
            Frames(3);
            Release();
            EXPECT_EQ(panel.name, "Panel"_intern);
            EXPECT_EQ(panel.style.rect.x.value, shown);
            EXPECT_EQ(Position(), 1u);
        }

        TEST_F(GestureInterruptionClientWriteTest, AnUndoOfARenameUnderTheDragLeavesTheElementDragged) {
            ASSERT_NO_FATAL_FAILURE(Prepare(GestureKind::Element));
            const float pressed = Value(GestureKind::Element);
            UIElement& panel = Panel();
            ASSERT_NO_FATAL_FAILURE(Begin(GestureKind::Element, {}));
            const float shown = panel.style.rect.x.value;
            ASSERT_NE(shown, pressed);
            ASSERT_NO_FATAL_FAILURE(Set("Hud", "UICanvasComponent", "elements[0].name", "\"Side\""));
            ASSERT_EQ(panel.name, "Side"_intern);
            ASSERT_NO_FATAL_FAILURE(UndoByClient());
            Frames(3);
            Release();
            EXPECT_EQ(panel.name, "Panel"_intern);
            EXPECT_EQ(panel.style.rect.x.value, shown);
            EXPECT_EQ(Position(), 1u);
        }

        // The abort takes back to what the drag began from, over an undo: a step that wrote the field since then keeps its value
        TEST_F(GestureInterruptionClientWriteTest, AnAbortAfterAnUndoKeepsAStepThatWroteWhatThePressHeld) {
            ASSERT_NO_FATAL_FAILURE(Prepare(GestureKind::ColliderHandle));
            const float friction = Collider().GetFriction();
            ASSERT_NO_FATAL_FAILURE(SetFriction());
            const float pressed = Value(GestureKind::ColliderHandle);
            ASSERT_NO_FATAL_FAILURE(Begin(GestureKind::ColliderHandle, {}));
            ASSERT_NO_FATAL_FAILURE(UndoByClient());
            ASSERT_FLOAT_EQ(Collider().GetFriction(), friction);
            Frames(3);
            ASSERT_NO_FATAL_FAILURE(SetFriction());
            ASSERT_NO_FATAL_FAILURE(Interrupt(GestureKind::ColliderHandle, Interruption::Tab));
            Finish(GestureKind::ColliderHandle);
            EXPECT_FLOAT_EQ(Collider().GetFriction(), kWrittenFriction);
            EXPECT_EQ(Value(GestureKind::ColliderHandle), pressed);
            EXPECT_EQ(Position(), 1u);
        }

        // The drag writes the rect, which is a part of the one field `style`: the rest of it is what the undo left
        TEST_F(GestureInterruptionClientWriteTest, AnUndoOfAnotherPartOfTheDraggedFieldStaysUndone) {
            ASSERT_NO_FATAL_FAILURE(Prepare(GestureKind::Element));
            const float fontSize = Panel().style.fontSize;
            const float pressed = Value(GestureKind::Element);
            ASSERT_NO_FATAL_FAILURE(Set("Hud", "UICanvasComponent", "elements[0].fontSize", "30"));
            ASSERT_NE(Panel().style.fontSize, fontSize);
            Frames(2);
            ASSERT_NO_FATAL_FAILURE(Begin(GestureKind::Element, {}));
            const float shown = Value(GestureKind::Element);
            ASSERT_NO_FATAL_FAILURE(UndoByClient());
            Frames(3);
            EXPECT_EQ(Panel().style.fontSize, fontSize);
            EXPECT_EQ(Value(GestureKind::Element), shown);
            Release();
            EXPECT_EQ(Panel().style.fontSize, fontSize);
            EXPECT_EQ(Value(GestureKind::Element), shown);
            ASSERT_EQ(Position(), 1u);
            ASSERT_NO_FATAL_FAILURE(Undo());
            EXPECT_EQ(Value(GestureKind::Element), pressed);
            EXPECT_EQ(Panel().style.fontSize, fontSize);
        }

        TEST_F(GestureInterruptionClientWriteTest, AnUndoOfTheWriteUnderAHiddenElementDragLeavesNoneOfTheDrag) {
            CheckUndoUnderAWrittenElementDrag(false, true);
        }

        TEST_F(GestureInterruptionClientWriteTest, AnUndoOfTheWriteUnderAReleasedElementDragLeavesOneStepOfTheDrag) {
            CheckUndoUnderAWrittenElementDrag(false, false);
        }

        TEST_F(GestureInterruptionClientWriteTest, AnUndoOfALaterWriteUnderAHiddenElementDragLeavesNoneOfTheDrag) {
            CheckUndoUnderAWrittenElementDrag(true, true);
        }

        TEST_F(GestureInterruptionClientWriteTest, TheStepOfAFinishedElementDragLeavesWhatAClientWroteUnderIt) {
            const String pristine = SceneText();
            ASSERT_NO_FATAL_FAILURE(Prepare(GestureKind::Element));
            const float pressed = Value(GestureKind::Element);
            ASSERT_NO_FATAL_FAILURE(Begin(GestureKind::Element, {}));
            ASSERT_NO_FATAL_FAILURE(Set("Hud", "UICanvasComponent", "elements[0].fontSize", "30"));
            Finish(GestureKind::Element);
            ASSERT_EQ(Position(), 2u);
            ASSERT_NO_FATAL_FAILURE(Undo());
            EXPECT_EQ(Value(GestureKind::Element), pressed);
            EXPECT_EQ(Panel().style.fontSize, 30.0f);
            ASSERT_NO_FATAL_FAILURE(Undo());
            EXPECT_EQ(SceneText(), pristine);
            EXPECT_FALSE(IsDirty());
        }

        TEST_F(GestureInterruptionClientWriteTest, TheStepOfAFinishedNodeDragStartsFromTheClientsX) {
            const String pristine = SceneText();
            ASSERT_NO_FATAL_FAILURE(Prepare(GestureKind::NodeGizmo));
            const float pressed = Value(GestureKind::NodeGizmo);
            ASSERT_NO_FATAL_FAILURE(Begin(GestureKind::NodeGizmo, {}));
            const float shown = Value(GestureKind::NodeGizmo);
            ASSERT_NO_FATAL_FAILURE(Set("Box", "TransformComponent", "x", "222"));
            EXPECT_EQ(Value(GestureKind::NodeGizmo), shown);
            Finish(GestureKind::NodeGizmo);
            ASSERT_EQ(Position(), 2u);
            ASSERT_NO_FATAL_FAILURE(Undo());
            EXPECT_EQ(Value(GestureKind::NodeGizmo), 222.0f);
            ASSERT_NO_FATAL_FAILURE(Undo());
            EXPECT_EQ(Value(GestureKind::NodeGizmo), pressed);
            EXPECT_EQ(SceneText(), pristine);
            EXPECT_FALSE(IsDirty());
        }

        TEST_F(GestureInterruptionClientWriteTest, AnAbortedNodeDragLeavesTheClientsX) {
            CheckAbortedNodeDrag("TransformComponent", "x", "222", true);
        }

        TEST_F(GestureInterruptionClientWriteTest, AnAbortBeforeAnotherMoveLeavesTheClientsX) {
            CheckAbortedNodeDrag("TransformComponent", "x", "222", false);
        }

        TEST_F(GestureInterruptionClientWriteTest, AnAbortedNodeDragLeavesTheClientsRotation) {
            CheckAbortedNodeDrag("TransformComponent", "rotation", "30", true);
        }

        TEST_F(GestureInterruptionClientWriteTest, AnAbortedNodeDragLeavesTheClientsWidth) {
            CheckAbortedNodeDrag("RectComponent", "width", "150", false);
        }

        // One call both writes into a dragged node and removes another one, which ends the drag in the middle of the call
        TEST_F(GestureInterruptionClientWriteTest, APutThatRemovesADraggedNodeLeavesWhatItWroteIntoAnother) {
            const auto active = [this] { return _scenes ? _scenes->GetActiveScene() : nullptr; };
            RegisterSceneSnapshotControl(_service, active);
            RegisterScenePutControl(_service, active, [] { return true; }, CoreManager::GetSceneEditHistory());
            const String pristine = SceneText();

            // The snapshot the put takes: the whole scene with the Box moved and no Walls, made and taken back ahead of the drag
            ASSERT_NO_FATAL_FAILURE(Set("Box", "TransformComponent", "x", "222"));
            ASSERT_NO_FATAL_FAILURE(ClientCall("scene_remove_node", R"({"node":"Walls"})"));
            ControlReply reply;
            _service.Post(MakeRequestText(1, "scene_snapshot", R"({"node":null})"), [&reply](const String& text) { reply = ControlReply(StringView(text)); });
            _service.Drain();
            ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
            const String snapshot = RawOf(reply.Result(), "snapshot");
            Frames(2);
            ASSERT_NO_FATAL_FAILURE(UndoByClient());
            ASSERT_NO_FATAL_FAILURE(UndoByClient());
            Frames(3);
            ASSERT_EQ(SceneText(), pristine);

            // One gizmo drag of both, held by the Box
            Click(At(kOnWalls.x, kOnWalls.y));
            Frames(kFramesBetweenClicks);
            ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
            Frames(1);
            Click(At(kOnBox.x, kOnBox.y));
            ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
            Frames(2);
            const float walls = PositionOf("Walls").x;
            ASSERT_NO_FATAL_FAILURE(Begin(GestureKind::NodeGizmo, {}));
            ASSERT_NE(PositionOf("Walls").x, walls);

            ASSERT_NO_FATAL_FAILURE(ClientCall("scene_put", "{{\"node\":null,\"snapshot\":{}}}"_format(snapshot)));
            ASSERT_EQ(Node("Walls"), nullptr);
            Finish(GestureKind::NodeGizmo);
            EXPECT_EQ(PositionOf("Box").x, 222.0f);
            ASSERT_EQ(Position(), 1u);
            ASSERT_NO_FATAL_FAILURE(Undo());
            EXPECT_EQ(SceneText(), pristine);
            EXPECT_FALSE(IsDirty());
        }

        TEST_F(GestureInterruptionClientWriteTest, AnAbortedColliderDragLeavesTheClientsSize) {
            CheckAbortedComponentDrag(GestureKind::ColliderHandle, "Walls", "BoxColliderComponent", "size.x");
        }

        TEST_F(GestureInterruptionClientWriteTest, AnAbortedRopePinDragLeavesTheClientsOffset) {
            CheckAbortedComponentDrag(GestureKind::RopePin, "Cord", "RopeComponent", "end.offset.x");
        }

        // So a save or the plan of a `scene_put` sees the scene without the drag
        TEST_F(GestureInterruptionClientWriteTest, AnActingCallReadsNoValueOfADragAndAQuietOneReadsIt) {
            float seen = 0.0f;
            const auto read = [this, &seen](ControlCall& call) {
                seen = Value(GestureKind::Element);
                call.ReplyEmpty();
            };
            _service.RegisterHandler("test_act", read);
            _service.RegisterHandler("test_read", read);
            _service.DescribeMethod("test_read", {.quiet = true});
            ASSERT_NO_FATAL_FAILURE(Prepare(GestureKind::Element));
            const float pressed = Value(GestureKind::Element);
            ASSERT_NO_FATAL_FAILURE(Begin(GestureKind::Element, {}));
            const float shown = Value(GestureKind::Element);
            ASSERT_NO_FATAL_FAILURE(ClientCall("test_act", "{}"));
            EXPECT_EQ(seen, pressed);
            EXPECT_EQ(Value(GestureKind::Element), shown);
            ASSERT_NO_FATAL_FAILURE(ClientCall("test_read", "{}"));
            EXPECT_EQ(seen, shown);
        }

        TEST_F(GestureInterruptionClientWriteTest, AGroupWrittenUnderADragHoldsNoValueOfTheDrag) {
            const String pristine = SceneText();
            ASSERT_NO_FATAL_FAILURE(Prepare(GestureKind::Element));
            ASSERT_NO_FATAL_FAILURE(Begin(GestureKind::Element, {}));
            const float shown = Value(GestureKind::Element);
            ASSERT_NO_FATAL_FAILURE(ClientCall("edit_begin", R"({"label":"Font"})"));
            ASSERT_NO_FATAL_FAILURE(Set("Hud", "UICanvasComponent", "elements[0].fontSize", "30"));
            ASSERT_NO_FATAL_FAILURE(ClientCall("edit_commit", "{}"));
            ASSERT_NO_FATAL_FAILURE(UndoByClient());
            Frames(3);
            EXPECT_EQ(Value(GestureKind::Element), shown);
            ASSERT_NO_FATAL_FAILURE(Interrupt(GestureKind::Element, Interruption::Tab));
            Finish(GestureKind::Element);
            EXPECT_EQ(Position(), 0u);
            EXPECT_EQ(SceneText(), pristine);
            EXPECT_FALSE(IsDirty());
        }

        INSTANTIATE_TEST_SUITE_P(Cells, GestureInterruptionTest, ::testing::ValuesIn(kCells), [](const ::testing::TestParamInfo<Cell>& info) {
            const String name = "{}By{}"_format(EnumUtils<GestureKind>::ToString(info.param.gesture), EnumUtils<Interruption>::ToString(info.param.interruption));
            return std::string(name.c_str());  //-NoStd: gtest takes the name of a case as a std::string
        });

    }  // namespace

}  // namespace BECore::Tests
