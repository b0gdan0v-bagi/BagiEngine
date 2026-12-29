// A gesture of the editor that something interrupts, over the real ViewportWidget and SceneEditorWidget with a mouse. Whatever interrupts it, the scene worked on
// keeps no half of it: it holds the text the interruption alone would leave, with no step of the gesture, or one finite edit with one step that an undo takes back.

#include <BECore/DockTabsTestSupport.h>
#include <BECore/Edit/PlaySession.h>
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
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <Widgets/Viewport/ViewportColliderGizmos.h>
#include <cmath>

namespace BECore::Tests {

    namespace {

        CORE_ENUM(GestureKind, uint8_t, NodeGizmo, Element, ColliderHandle, RopePin)
        CORE_ENUM(Interruption, uint8_t, Tab, Closed, Play, Stop, ClientUndo, ClientUndoThenTab)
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
            {GestureKind::Element, Interruption::Tab, Kept::Nothing},
            {GestureKind::Element, Interruption::Closed, Kept::Nothing},
            {GestureKind::Element, Interruption::Stop, Kept::Nothing},
            {GestureKind::Element, Interruption::ClientUndo, Kept::OneStep},
            {GestureKind::Element, Interruption::ClientUndoThenTab, Kept::Nothing},
            {GestureKind::ColliderHandle, Interruption::Tab, Kept::Nothing},
            {GestureKind::ColliderHandle, Interruption::Closed, Kept::Nothing},
            {GestureKind::ColliderHandle, Interruption::Stop, Kept::Nothing},
            {GestureKind::ColliderHandle, Interruption::ClientUndo, Kept::OneStep},
            {GestureKind::ColliderHandle, Interruption::ClientUndoThenTab, Kept::Nothing},
            {GestureKind::RopePin, Interruption::Tab, Kept::Nothing},
            {GestureKind::RopePin, Interruption::Closed, Kept::Nothing},
            {GestureKind::RopePin, Interruption::Play, Kept::Nothing},
            {GestureKind::RopePin, Interruption::Stop, Kept::Nothing},
            {GestureKind::RopePin, Interruption::ClientUndo, Kept::OneStep},
            {GestureKind::RopePin, Interruption::ClientUndoThenTab, Kept::Nothing},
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
        <elements><element type="UIElement" name="Panel" x="100" y="350" width="150" height="100" color="10,20,30,255"/></elements>
      </component>
    </components></node>
    <node name="Locked"><components><component type="TransformComponent" x="700" y="500"/></components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr const char* kBehindViewport = "Behind the viewport";
        constexpr ImVec2 kViewportSize{800.0f, 600.0f};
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

                ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
                DockAsTabs(kViewport, kBehindViewport, kViewportSize);
                Frames(3);
                ImGui::SetWindowFocus(kViewport);
                Frames(3);
                const ImGuiWindow* const window = ImGui::FindWindowByName(kViewport);
                ASSERT_NE(window, nullptr);
                ASSERT_TRUE(window->DockTabIsVisible);
                _imageMin = window->ContentRegionRect.Min;
            }

            void TearDown() override {
                // While the scenes and the widgets are there: a Stop puts the scenes back
                CoreManager::GetPlaySession().Stop();
                ViewportEditorHarness::TearDown();
            }

            void UpdateOtherWidgets() override {
                ViewportEditorHarness::UpdateOtherWidgets();
                ImGui::Begin(kBehindViewport);
                ImGui::End();
            }

            [[nodiscard]] String SceneText() const {
                return AuthoredNodesText(_main->GetRootNode());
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
                }
            }

            /// The press and the move of the gesture; the button stays down
            void Begin(GestureKind gesture) {
                ImVec2 grip;
                ASSERT_NO_FATAL_FAILURE(FindGrip(gesture, grip));
                const String held = SceneText();
                MouseMoveTo(grip);
                MouseButton(true);
                _pointerAt = {grip.x + kDragBy.x, grip.y + kDragBy.y};
                MouseMoveTo(_pointerAt);
                ASSERT_NE(SceneText(), held) << "the gesture did not reach the scene";
            }

            /// What a person does next: the hand goes on and lets the button go
            void Finish() {
                _pointerAt = {_pointerAt.x + kMoveOnBy.x, _pointerAt.y + kMoveOnBy.y};
                MouseMoveTo(_pointerAt);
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

            void Interrupt(Interruption interruption) {
                const ImGuiWindow* const viewport = ImGui::FindWindowByName(kViewport);
                ASSERT_NE(viewport, nullptr);
                switch (interruption) {
                    case Interruption::Tab:
                        ImGui::SetWindowFocus(kBehindViewport);
                        Frames(3);
                        ASSERT_FALSE(viewport->DockTabIsVisible);
                        break;
                    case Interruption::Closed:
                        EditorCommandEvent::Emit(EditorCommandIds::kViewViewport);
                        Frames(3);
                        ASSERT_FALSE(viewport->WasActive);
                        break;
                    case Interruption::Play:
                        Play();
                        break;
                    case Interruption::Stop:
                        Stop();
                        break;
                    case Interruption::ClientUndo:
                        ClientCall("undo", "{}");
                        ASSERT_EQ(Position(), 0u);
                        Frames(3);
                        break;
                    case Interruption::ClientUndoThenTab:
                        ASSERT_NO_FATAL_FAILURE(Interrupt(Interruption::ClientUndo));
                        ASSERT_NO_FATAL_FAILURE(Interrupt(Interruption::Tab));
                        break;
                }
            }

            Scene* _main = nullptr;
            ImVec2 _pointerAt{0.0f, 0.0f};
        };

        TEST_P(GestureInterruptionTest, LeavesNoHalfOfTheGesture) {
            const Cell cell = GetParam();
            const String pristine = SceneText();
            ASSERT_NO_FATAL_FAILURE(Prepare(cell.gesture));
            if (cell.interruption == Interruption::ClientUndo || cell.interruption == Interruption::ClientUndoThenTab) {
                // The step the client takes back is one of the very number the interrupted gesture changes
                ASSERT_NO_FATAL_FAILURE(Begin(cell.gesture));
                Finish();
                ASSERT_EQ(Position(), 1u);
            }
            if (cell.interruption == Interruption::Stop) {
                ASSERT_NO_FATAL_FAILURE(Play());
            }

            ASSERT_NO_FATAL_FAILURE(Begin(cell.gesture));
            ASSERT_NO_FATAL_FAILURE(Interrupt(cell.interruption));
            Finish();
            if (cell.interruption == Interruption::Play) {
                ASSERT_NO_FATAL_FAILURE(Stop());
            }

            if (cell.kept == Kept::Nothing) {
                EXPECT_EQ(Position(), 0u);
                EXPECT_EQ(SceneText(), pristine);
                EXPECT_FALSE(IsDirty());
                return;
            }
            ASSERT_EQ(Position(), 1u);
            EXPECT_NE(SceneText(), pristine);
            EXPECT_TRUE(IsDirty());
            EXPECT_TRUE(std::isfinite(Value(cell.gesture)));
            EditorCommandEvent::Emit(EditorCommandIds::kEditUndo);
            Frames(3);
            EXPECT_EQ(SceneText(), pristine);
            EXPECT_FALSE(IsDirty());
        }

        INSTANTIATE_TEST_SUITE_P(Cells, GestureInterruptionTest, ::testing::ValuesIn(kCells), [](const ::testing::TestParamInfo<Cell>& info) {
            const String name = "{}By{}"_format(EnumUtils<GestureKind>::ToString(info.param.gesture), EnumUtils<Interruption>::ToString(info.param.interruption));
            return std::string(name.c_str());  //-NoStd: gtest takes the name of a case as a std::string
        });

    }  // namespace

}  // namespace BECore::Tests
