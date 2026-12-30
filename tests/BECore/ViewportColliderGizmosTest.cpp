// The Collider tool of the viewport over a real ImGui frame: which presses it takes, how a drag ends and the key that chooses it.

#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Physics/PhysicsSceneTestSupport.h>
#include <Common/AllocCheck.h>
#include <Common/ImGuiHarness.h>
#include <Events/SubscriptionHolder.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/SphereColliderComponent.h>
#include <Widgets/Viewport/ViewportColliderGizmos.h>
#include <Widgets/Viewport/ViewportToolbarModel.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        /// A node of 40 by 20 whose middle is at (120, 210), with a box that fits it and a circle of radius 30 about the same point
        constexpr StringView kNode = R"(<node name="Box"><components><component type="TransformComponent" x="100" y="200"/><component type="RectComponent" width="40" height="20"/>
            <component type="BoxColliderComponent"/><component type="SphereColliderComponent" radius="30"/></components></node>)";

        /// The image is the whole display at scale 1 and the scene was never drawn, so a screen point is a scene point
        constexpr ImVec2 kSize{800.0f, 600.0f};
        constexpr ImVec2 kOnRight{140.0f, 210.0f};
        constexpr ImVec2 kDragged{150.0f, 210.0f};

        class ViewportColliderGizmosTest : public PhysicsSceneTest, public SubscriptionHolder, public ImGuiHarness {
        protected:
            void SetUp() override {
                PhysicsSceneTest::SetUp();
                ASSERT_NO_FATAL_FAILURE(Load(kNode));
                StartImGui({.displaySize = kSize, .fonts = ImGuiHarnessFonts::None, .itemIndex = false, .trickle = false});
                ImGui::GetIO().ConfigMacOSXBehaviors = false;  // Ctrl is Ctrl on every system
                _settings.tool = Gizmo::Tool::Collider;
                Subscribe<ColliderEditEvent, &ViewportColliderGizmosTest::OnEdit>(this);
            }

            void TearDown() override {
                _gizmos.AbortDrag(&Main());
                CoreManager::GetPlaySession().Reset();
                StopImGui();
                PhysicsSceneTest::TearDown();
            }

            void OnEdit(const ColliderEditEvent& event) {
                _phases.push_back(event.phase);
            }

            void OnDraw() override {
                ImGui::SetNextWindowPos({0.0f, 0.0f});
                ImGui::SetNextWindowSize(kSize);
                ImGui::Begin("Viewport");
                (*_body)();
                ImGui::End();
            }

            void InFrame(FunctionRef<void()> body) {
                _body = &body;
                ImGuiHarness::Frame();
                _body = nullptr;
            }

            /// One frame of the tool with the pointer at @p mouse and the left button @p down; true when it took the press
            bool Frame(const ImVec2& mouse, bool down) {
                ImGui::GetIO().AddMousePosEvent(mouse.x, mouse.y);
                ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, down);
                return Step();
            }

            /// One frame of the tool over what ImGui's queue holds; true when it took the press
            bool Step() {
                bool took = false;
                InFrame([&] {
                    SceneNode* const selection[] = {&Node("Box")};
                    const Span<SceneNode* const> selected = _selectNothing ? Span<SceneNode* const>{} : Span<SceneNode* const>(selection);
                    const ViewportFrame frame = MakeViewportFrame(ViewportCamera{}, {0.0f, 0.0f}, kSize, kSize, 1.0f);
                    took = _gizmos.Update({&Main(), selected, &frame, true, true, true, _settings});
                });
                return took;
            }

            bool Press(const ImVec2& mouse) {
                Frame(mouse, false);
                return Frame(mouse, true);
            }

            float Width() const {
                return Component<BoxColliderComponent>("Box").GetSize().x;
            }

            ViewportColliderGizmos _gizmos;
            ViewportGizmoSettings _settings;
            Vector<ColliderEditPhase> _phases;
            bool _selectNothing = false;
            /// What InFrame draws in the window of the frame
            const FunctionRef<void()>* _body = nullptr;
        };

    }  // namespace

    TEST_F(ViewportColliderGizmosTest, APressOnAHandleIsTakenAndTheReleaseCommitsTheDrag) {
        EXPECT_FALSE(Press({400.0f, 400.0f})) << "a press away from every handle is the viewport's";
        Frame({400.0f, 400.0f}, false);
        ASSERT_TRUE(Press(kOnRight));
        Frame(kDragged, true);
        Frame(kDragged, false);

        EXPECT_FALSE(_gizmos.IsDragging());
        EXPECT_NEAR(Width(), 60.0f, 0.01f);
        ASSERT_EQ(_phases.size(), 3u);
        EXPECT_EQ(_phases.back(), ColliderEditPhase::Commit);
    }

    TEST_F(ViewportColliderGizmosTest, AHandlePressThatNeverMovedWritesNoSizeWithTheSnapOn) {
        _settings.snap.position = true;
        _settings.snap.positionStep = 7.0f;  // the fitted box is no multiple of it
        ASSERT_TRUE(Press(kOnRight));
        Frame(kOnRight, true);
        Frame(kOnRight, false);

        EXPECT_EQ(Width(), 0.0f);
        EXPECT_EQ(_phases.back(), ColliderEditPhase::Cancel);
    }

    TEST_F(ViewportColliderGizmosTest, AnotherToolOrEscapeEndsADragAndGivesTheSizeBack) {
        ASSERT_TRUE(Press(kOnRight));
        Frame(kDragged, true);
        _settings.tool = Gizmo::Tool::Translate;
        Frame(kDragged, true);
        EXPECT_FALSE(_gizmos.IsDragging());
        EXPECT_EQ(Width(), 0.0f);

        _settings.tool = Gizmo::Tool::Collider;
        ASSERT_TRUE(Press(kOnRight));
        Frame(kDragged, true);
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
        Frame(kDragged, true);
        EXPECT_FALSE(_gizmos.IsDragging());
        EXPECT_EQ(Width(), 0.0f);
        EXPECT_EQ(_phases.back(), ColliderEditPhase::Cancel);
    }

    TEST_F(ViewportColliderGizmosTest, ADragThatLosesThePointerCommitsTheLastSize) {
        ASSERT_TRUE(Press(kOnRight));
        Frame(kDragged, true);
        ImGui::GetIO().AddFocusEvent(false);
        Step();

        EXPECT_FALSE(_gizmos.IsDragging());
        EXPECT_NEAR(Width(), 60.0f, 0.01f);
        ASSERT_FALSE(_phases.empty());
        EXPECT_EQ(_phases.back(), ColliderEditPhase::Commit);
    }

    TEST_F(ViewportColliderGizmosTest, UnderAnotherToolAndOnALockedNodeNoPressIsTaken) {
        _settings.tool = Gizmo::Tool::Scale;
        EXPECT_FALSE(Press(kOnRight));
        Frame(kOnRight, false);
        _settings.tool = Gizmo::Tool::Collider;
        Node("Box").SetEditorFlags(EditorFlags::Locked);
        EXPECT_FALSE(Press(kOnRight));
        EXPECT_TRUE(_phases.empty());
    }

    TEST_F(ViewportColliderGizmosTest, OnANodeMadeAtRunTimeNoPressIsTakenAndTheToolSaysWhy) {
        Node("Box").SetGenerated(true);
        CoreManager::GetPlaySession().BeginEditing();

        EXPECT_FALSE(Press(kOnRight));

        EXPECT_TRUE(_phases.empty());
        EXPECT_NE(String(_gizmos.GetNotice()).find("run time"), String::npos);
    }

    TEST_F(ViewportColliderGizmosTest, CtrlAtThePressFlipsThePositionSnapForTheWholeDrag) {
        _settings.snap.positionStep = 8.0f;
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        ASSERT_TRUE(Press(kOnRight));
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
        Frame(kDragged, true);
        EXPECT_NEAR(Width(), 64.0f, 0.01f);
    }

    TEST_F(ViewportColliderGizmosTest, OfEveryColliderOfTheNodeTheNearestHandleWins) {
        Vector<ShownCollider> shown;
        CollectColliderOutlines(Node("Box"), shown);
        ASSERT_EQ(shown.size(), 2u);
        const auto pick = [&shown](Vec2 point) { return PickColliderHandle({shown.data(), shown.size()}, point, 8.0f); };
        // The right side of the box is at x = 140, that of the circle at x = 150
        EXPECT_EQ(Require(pick({144.0f, 210.0f})).collider, &Component<BoxColliderComponent>("Box"));
        EXPECT_EQ(Require(pick({146.0f, 210.0f})).collider, &Component<SphereColliderComponent>("Box"));
        EXPECT_FALSE(pick({200.0f, 210.0f}).has_value());
    }

    TEST_F(ViewportColliderGizmosTest, ASteadyFrameOverAHandleAllocatesNothing) {
        Frame(kOnRight, false);
        Frame(kOnRight, false);
        ExpectNoAllocations([&] { Frame(kOnRight, false); });
    }

    TEST_F(ViewportColliderGizmosTest, WithoutHandlesTheToolSaysWhetherTheSelectionTheLockOrTheNodeIsWhy) {
        Frame(kOnRight, false);
        EXPECT_TRUE(_gizmos.GetNotice().empty()) << "handles are shown, so there is nothing to say";

        _selectNothing = true;
        Frame(kOnRight, false);
        const String nothing(_gizmos.GetNotice());
        _selectNothing = false;

        Node("Box").SetEditorFlags(EditorFlags::Locked);
        Frame(kOnRight, false);
        const String locked(_gizmos.GetNotice());
        Node("Box").SetEditorFlags(EditorFlags::None);

        Node("Box").RemoveComponent("BoxColliderComponent"_intern);
        Node("Box").RemoveComponent("SphereColliderComponent"_intern);
        EXPECT_FALSE(Press(kOnRight));
        const String bare(_gizmos.GetNotice());

        EXPECT_FALSE(nothing.empty());
        EXPECT_FALSE(locked.empty());
        EXPECT_FALSE(bare.empty());
        EXPECT_NE(nothing, locked);
        EXPECT_NE(nothing, bare);
        EXPECT_NE(locked, bare);

        _settings.tool = Gizmo::Tool::Translate;
        Frame(kOnRight, false);
        EXPECT_TRUE(_gizmos.GetNotice().empty()) << "the line belongs to the Collider tool";
    }

    TEST_F(ViewportColliderGizmosTest, TheKeyCPicksTheColliderTool) {
        const IntrusivePtr<ViewportToolbarModel> toolbar = BECore::New<ViewportToolbarModel>();
        const ViewportGizmos nodeGizmos;
        InFrame([] {});
        ImGui::GetIO().AddKeyEvent(ImGuiKey_C, true);
        InFrame([&] { nodeGizmos.ReadKeys(*toolbar); });
        EXPECT_EQ(toolbar->GetGizmoSettings().tool, Gizmo::Tool::Collider);
    }

}  // namespace BECore::Tests
