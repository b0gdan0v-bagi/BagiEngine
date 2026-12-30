// What the viewport answers where it does nothing: a selected element that takes no drag, the lines in its corner, F with nothing to frame, and the tool keys after a pick has left
// the focus on the Scene Editor.

#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIStack.h>
#include <BECore/ViewportWidgetHarness.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/SceneEditor/SceneSelection.h>
#include <Widgets/Viewport/ViewportUIGizmos.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kCanvasSize{800.0f, 600.0f};

        // The canvas is the output (scale 1)
        constexpr const char* kCanvasScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize"/>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        class ViewportElementOutlineTest : public ::testing::Test, public ImGuiHarness {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _renderer = New<RecordingRenderer>();
                CoreManager::GetRendererManager().SetRenderer(_renderer);
                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(kCanvasScenesXml));
                _manager = LoadTestScenes(deserializer);
                ASSERT_FALSE(deserializer.HasErrors());
                _manager->Initialize();
                _manager->SetActiveScene("Main"_intern);
                _hud = _manager->GetActiveScene()->GetRootNode().GetChildren().front().Get();
                _canvas = _hud->GetComponent<UICanvasComponent>();
                ASSERT_TRUE(_canvas);

                _stack = New<UIStack>();
                _stack->name = "Row"_intern;
                _stack->style.rect.width = UILength::Px(300.0f);
                _stack->style.rect.height = UILength::Px(100.0f);
                _canvas->GetRoot().children.push_back(_stack);
                _child = _stack->AddChild("Child"_intern);
                _child->style.rect.width = UILength::Px(50.0f);
                _child->style.rect.height = UILength::Px(50.0f);
                _canvas->Invalidate();
                _manager->DrawAll();

                StartImGui({.displaySize = kCanvasSize, .fonts = ImGuiHarnessFonts::None, .itemIndex = false});
            }

            void TearDown() override {
                StopImGui();
                _stack = {};
                _child = {};
                _canvas = {};
                _manager.Reset();
                CoreManager::GetRendererManager().SetRenderer({});
            }

            struct Drawn {
                int accent = 0;  ///< vertices of the accent colour: the outline of the element
                int all = 0;     ///< every vertex of the window: the handles and the anchor widget add to it
            };

            /// What one frame of the gizmos draws with @p element selected
            Drawn Draw(const UIElement& element) {
                _gizmos.OnSelected({_manager->GetActiveScene(), _hud, &element});
                Drawn drawn;
                InViewportWindow([&] {
                    const ViewportFrame frame = MakeViewportFrame(ViewportCamera{}, {0.0f, 0.0f}, kCanvasSize, kCanvasSize, 1.0f);
                    _gizmos.Update({_manager->GetActiveScene(), _hud, &frame, true, true, false});
                    const ImU32 accent = ImGui::ColorConvertFloat4ToU32(GetImGuiPalette().accent);
                    const ImDrawList& drawList = *ImGui::GetWindowDrawList();
                    drawn = {0, drawList.VtxBuffer.Size};
                    for (const ImDrawVert& vertex : drawList.VtxBuffer) {
                        drawn.accent += vertex.col == accent ? 1 : 0;
                    }
                });
                return drawn;
            }

            /// One frame with @p draw inside the window of the viewport, which covers the canvas
            void InViewportWindow(MoveOnlyFunction<void()> draw) {
                _draw = std::move(draw);
                Frame();
                _draw = {};
            }

            void OnDraw() override {
                ImGui::SetNextWindowPos({0.0f, 0.0f});
                ImGui::SetNextWindowSize(kCanvasSize);
                ImGui::Begin("Viewport");
                _draw();
                ImGui::End();
            }

            MoveOnlyFunction<void()> _draw;
            IntrusivePtr<RecordingRenderer> _renderer;
            IntrusivePtr<SceneManager> _manager;
            SceneNode* _hud = nullptr;
            IntrusivePtr<UICanvasComponent> _canvas;
            IntrusivePtr<UIStack> _stack;
            IntrusivePtr<UIElement> _child;
            ViewportUIGizmos _gizmos;
        };

        /// The Info toasts the editor showed
        class InfoToasts : public SubscriptionHolder {
        public:
            InfoToasts() {
                Subscribe<EditorToastEvent, &InfoToasts::OnToast>(this);
            }

            int count = 0;

        private:
            void OnToast(const EditorToastEvent& event) {
                count += event.level == ToastLevel::Info ? 1 : 0;
            }
        };

        constexpr ImVec2 kOtherWindowPos{900.0f, 0.0f};
        constexpr ImVec2 kOtherWindowSize{300.0f, 300.0f};

        class ViewportKeysTest : public ViewportWidgetHarness {
        protected:
            /// A frame with a window named @p other beside the Viewport: it takes the focus with @p focus, and with @p typing a text field of it is active
            void FrameBeside(const char* other, bool focus, bool typing) {
                _other = other;
                _otherTakesFocus = focus;
                _isTyping = typing;
                Frame();
                _other = nullptr;
            }

            void UpdateOtherWidgets() override {
                if (_other == nullptr) {
                    return;
                }
                ImGui::SetNextWindowPos(kOtherWindowPos);
                ImGui::SetNextWindowSize(kOtherWindowSize);
                if (_otherTakesFocus) {
                    ImGui::SetNextWindowFocus();
                }
                ImGui::Begin(_other);
                if (_isTyping) {
                    ImGui::SetKeyboardFocusHere();
                }
                ImGui::InputText("##field", _text.data(), _text.size());
                ImGui::End();
            }

            /// The tool that pressing E asks for while @p other holds the focus
            Optional<Gizmo::Tool> PressToolKey(const char* other, bool typing) {
                FrameBeside(other, true, typing);
                FrameBeside(other, false, typing);
                FrameBeside(other, false, typing);
                _toolbar.tool.reset();
                ImGui::GetIO().AddKeyEvent(ImGuiKey_E, true);
                FrameBeside(other, false, typing);
                ImGui::GetIO().AddKeyEvent(ImGuiKey_E, false);
                FrameBeside(other, false, typing);
                return _toolbar.tool;
            }

            void FrameSelected() {
                EditorCommandEvent::Emit(EditorCommandIds::kViewportFrameSelected);
                Frames(2);
            }

            Array<char, 16> _text{};
            const char* _other = nullptr;
            bool _otherTakesFocus = false;
            bool _isTyping = false;
        };

    }  // namespace

    TEST_F(ViewportElementOutlineTest, AnElementThatTakesNoDragIsStillOutlined) {
        ASSERT_EQ(UIElementDrag::CanDrag(_canvas->GetLayout(), *_child), CanDragReason::NoBox) << "the stack places its child";
        EXPECT_GT(Draw(*_child).accent, 0);

        const Drawn draggable = Draw(*_stack);
        _hud->SetEditorFlags(EditorFlags::Locked);
        const Drawn locked = Draw(*_stack);
        EXPECT_GT(locked.accent, 0);
        EXPECT_LT(locked.all, draggable.all) << "the outline alone, without handles and petals";
    }

    TEST_F(ViewportElementOutlineTest, AnElementWithNoAreaIsNotOutlined) {
        _child->style.visible = false;
        _canvas->Invalidate();
        _manager->DrawAll();
        ASSERT_TRUE(_child->rect.IsEmpty());
        EXPECT_EQ(Draw(*_child).accent, 0);
    }

    TEST_F(ViewportElementOutlineTest, TwoLinesOfTheCornerDoNotOverlap) {
        ImVec2 lower;
        ImVec2 upper;
        InViewportWindow([&] {
            const ViewportFrame frame = MakeViewportFrame(ViewportCamera{}, {0.0f, 0.0f}, kCanvasSize, kCanvasSize, 1.0f);
            const ImDrawList& drawList = *ImGui::GetWindowDrawList();
            // The top and the bottom of what a row adds to the draw list
            const auto extent = [&](int row) {
                const int first = drawList.VtxBuffer.Size;
                DrawViewportNotice(frame, "Why not", row);
                ImVec2 range{kCanvasSize.y, 0.0f};
                for (int i = first; i < drawList.VtxBuffer.Size; ++i) {
                    range.x = std::min(range.x, drawList.VtxBuffer[i].pos.y);
                    range.y = std::max(range.y, drawList.VtxBuffer[i].pos.y);
                }
                return range;
            };
            lower = extent(0);
            upper = extent(1);
        });
        EXPECT_LT(upper.y, lower.x);
    }

    TEST_F(ViewportKeysTest, AToolKeyIsReadWithTheFocusOnTheSceneEditorAndOnNoOtherWindow) {
        EXPECT_EQ(PressToolKey(kSceneEditorWindowName, false), Gizmo::Tool::Rotate);
        EXPECT_FALSE(PressToolKey("Chat", false).has_value());
        EXPECT_FALSE(PressToolKey(kSceneEditorWindowName, true).has_value()) << "a letter typed into a field is the field's";
    }

    TEST_F(ViewportKeysTest, FramingNothingSaysSoAndFramingANodeDoesNot) {
        InfoToasts toasts;
        FrameSelected();
        EXPECT_EQ(toasts.count, 1);

        SelectBox();
        Frame();
        FrameSelected();
        EXPECT_EQ(toasts.count, 1);
        EXPECT_TRUE(_toolbar.moved) << "the camera framed the node";
    }

}  // namespace BECore::Tests
