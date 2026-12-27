// The handles of a rope's pins, seen through a 3D camera, and one drag of them: what is written, the phases it tells and where it gives up.

#include <BECore/Edit/PlayEvents.h>
#include <BECore/Physics/PhysicsRopeTestSupport.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/SceneCatalog.h>
#include <Common/AllocCheck.h>
#include <Common/RecordingRenderer.h>
#include <Events/SceneEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/Viewport/RopeEditSession.h>
#include <Widgets/Viewport/ViewportColliderGizmos.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        /// 10 m in front of the origin. With a vertical field of 90 degrees an output 600 high shows 300 / depth pixels per metre
        constexpr StringView kCamera = R"(<node name="Camera"><components><component type="TransformComponent" z="10"/>
            <component type="Camera3DComponent" fovYDegrees="90" nearPlane="1" farPlane="100"/></components></node>)";
        constexpr float kHandleTolerance = 0.01f;
        constexpr float kOffsetTolerance = 1.0e-4f;

        RopePin PinTo(StringView node, const Vec3& offset = {}) {
            RopePin pin;
            pin.node = String(node);
            pin.offset = offset;
            return pin;
        }

        struct Told {
            RopeEditPhase phase;
            const SceneNode* node;
            const RopeComponent* component;
            RopeEnd end;
            Vec3 before;
            Vec3 after;
        };

        class RopeEditSessionTest : public PhysicsModelScene3DTest, public SubscriptionHolder {
        protected:
            void SetUp() override {
                PhysicsModelScene3DTest::SetUp();
                _renderer = New<RecordingRenderer>();
                CoreManager::GetRendererManager().SetRenderer(_renderer);
                Subscribe<RopeEditEvent, &RopeEditSessionTest::OnEdit>(this);
            }

            void TearDown() override {
                EngineEnvironment::UseSceneManager({});
                PhysicsModelScene3DTest::TearDown();
                CoreManager::GetRendererManager().SetRenderer({});
            }

            /// A scene of @p nodes as the camera sees it, drawn once so that it has an output to project onto
            void LoadSeen(StringView nodes) {
                ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, kCamera, nodes)));
                EngineEnvironment::UseSceneManager(_manager);
                Main().Draw();
            }

            /// One frame of the Collider tool over the rope node in an ImGui context; true when it took the press. The image is the whole display at scale 1, so a screen point is a
            /// scene point
            bool StepColliderTool(ViewportColliderGizmos& gizmos) {
                const ImVec2 size = ImGui::GetIO().DisplaySize;
                ViewportGizmoSettings settings;
                settings.tool = Gizmo::Tool::Collider;
                ImGui::NewFrame();
                ImGui::SetNextWindowPos({0.0f, 0.0f});
                ImGui::SetNextWindowSize(size);
                ImGui::Begin("Viewport");
                SceneNode* const selection[] = {&Node("Rope")};
                const ViewportFrame viewport = MakeViewportFrame(ViewportCamera{}, {0.0f, 0.0f}, size, size, 1.0f);
                const bool took = gizmos.Update({&Main(), selection, &viewport, true, true, true, settings});
                ImGui::End();
                ImGui::Render();
                return took;
            }

            void OnEdit(const RopeEditEvent& event) {
                _told.push_back({event.phase, event.node, event.component, event.end, event.before, event.after});
            }

            RopeComponent& TheRope() const {
                return Component<RopeComponent>("Rope");
            }

            Vector<RopeHandle> Handles() {
                const auto handles = FindRopeHandles(TheRope(), _pathBuffer);
                return {handles.begin(), handles.end()};
            }

            static void ExpectNear(Vec2 actual, Vec2 expected) {
                EXPECT_NEAR(actual.x, expected.x, kHandleTolerance);
                EXPECT_NEAR(actual.y, expected.y, kHandleTolerance);
            }

            static void ExpectNear(const Vec3& actual, const Vec3& expected) {
                EXPECT_LT(Distance(actual, expected), kOffsetTolerance) << "(" << actual.x << ", " << actual.y << ", " << actual.z << ")";
            }

            void ExpectPhases(std::initializer_list<RopeEditPhase> phases) const {
                ASSERT_EQ(_told.size(), phases.size());
                size_t index = 0;
                for (const RopeEditPhase phase : phases) {
                    EXPECT_EQ(_told[index].phase, phase) << "event " << index;
                    ++index;
                }
            }

            IntrusivePtr<RecordingRenderer> _renderer;
            RopeEditSession _session;
            Vector<Told> _told;
            String _pathBuffer;
        };

    }  // namespace

    TEST_F(RopeEditSessionTest, EveryPinnedEndHasAHandleWhereTheCameraShowsTheHeldPoint) {
        ASSERT_NO_FATAL_FAILURE(LoadSeen(Format("{}{}{}", Peg("Left", -2, 1), Peg("Right", 2, 1), Rope("Left", "Right"))));

        ASSERT_EQ(Handles().size(), 2u);
        EXPECT_EQ(Handles()[0].end, RopeEnd::Start);
        ExpectNear(Handles()[0].position, {340.0f, 270.0f});
        EXPECT_EQ(Handles()[1].end, RopeEnd::End);
        ExpectNear(Handles()[1].position, {460.0f, 270.0f});

        TheRope().SetStart(PinTo("Left", {1.0f, 0.0f, 0.0f}));
        TheRope().SetEnd({});
        ASSERT_EQ(Handles().size(), 1u) << "a free end has none";
        ExpectNear(Handles()[0].position, {370.0f, 270.0f});

        TheRope().SetStart(PinTo("Left", {0.0f, 0.0f, 20.0f}));
        EXPECT_TRUE(Handles().empty()) << "behind the camera";
        TheRope().SetStart(PinTo("Nowhere"));
        EXPECT_TRUE(Handles().empty());
    }

    TEST_F(RopeEditSessionTest, ASceneWithoutACameraBeforeItsFirstDrawOrSimulatedIn2DHasNoHandle) {
        const String rope = Format("{}{}", Peg("Left", -2, 1), Rope("Left", ""));
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, rope)));
        Main().Draw();
        EXPECT_TRUE(Handles().empty());

        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, kCamera, rope)));
        EXPECT_TRUE(Handles().empty());

        constexpr StringView kWorld2D = R"(<node name="World"><components><component type="PhysicsWorld2DComponent"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld2D, kCamera, rope)));
        Main().Draw();
        EXPECT_TRUE(Handles().empty());
    }

    TEST_F(RopeEditSessionTest, ADragMovesTheOffsetInThePlaneThatFacesTheCameraAndIsCommitted) {
        // Halfway to the camera, turned a quarter about Z and twice the size
        const String turned = Peg("Hook", 0, 0, R"(z="5" scaleX="2" scaleY="2" scaleZ="2")", R"(<rotation x="0" y="0" z="0.70710678" w="0.70710678"/>)");
        ASSERT_NO_FATAL_FAILURE(LoadSeen(Format("{}{}", turned, Rope("Hook", ""))));
        const Vec2 handle = Handles()[0].position;
        const Vec2 press = handle + Vec2{3.0f, 0.0f};

        ASSERT_TRUE(_session.Begin(Main(), TheRope(), RopeEnd::Start, press));
        _session.Update(Main(), press + Vec2{10.0f, 0.0f});
        _session.Update(Main(), press + Vec2{60.0f, -60.0f});
        _session.Finish(Main());

        // At a depth of 5 the 60 pixels are a metre, right and up; the node turns that into its -Y and halves it
        ExpectNear(TheRope().GetStart().offset, {0.5f, -0.5f, 0.0f});
        ExpectNear(Handles()[0].position, handle + Vec2{60.0f, -60.0f});
        EXPECT_FALSE(_session.IsActive());
        ASSERT_NO_FATAL_FAILURE(ExpectPhases({RopeEditPhase::Begin, RopeEditPhase::Change, RopeEditPhase::Change, RopeEditPhase::Commit}));
        EXPECT_EQ(_told.back().node, &Node("Rope"));
        EXPECT_EQ(_told.back().component, &TheRope());
        EXPECT_EQ(_told.back().end, RopeEnd::Start);
        EXPECT_EQ(_told.back().before, Vec3{});
        EXPECT_EQ(_told.back().after, Vec3{TheRope().GetStart().offset});
    }

    TEST_F(RopeEditSessionTest, AnAbortGivesTheOffsetBackAndAPressThatDoesNotMoveIsNoEdit) {
        ASSERT_NO_FATAL_FAILURE(LoadSeen(Format("{}{}", Peg("Right", 2, 1), Rope("", "Right"))));
        TheRope().SetEnd(PinTo("Right", {0.5f, 0.0f, 0.0f}));
        EXPECT_FALSE(_session.Begin(Main(), TheRope(), RopeEnd::Start, {})) << "a free end has no handle";
        const Vec2 press = Handles()[0].position;

        ASSERT_TRUE(_session.Begin(Main(), TheRope(), RopeEnd::End, press));
        EXPECT_FALSE(_session.Begin(Main(), TheRope(), RopeEnd::End, press));
        _session.Update(Main(), press + Vec2{30.0f, 0.0f});
        ExpectNear(TheRope().GetEnd().offset, {1.5f, 0.0f, 0.0f});
        _session.Abort(&Main());

        EXPECT_EQ(Vec3{TheRope().GetEnd().offset}, (Vec3{0.5f, 0.0f, 0.0f}));
        ASSERT_NO_FATAL_FAILURE(ExpectPhases({RopeEditPhase::Begin, RopeEditPhase::Change, RopeEditPhase::Cancel}));

        _told.clear();
        ASSERT_TRUE(_session.Begin(Main(), TheRope(), RopeEnd::End, press));
        _session.Update(Main(), press);
        _session.Finish(Main());
        ASSERT_NO_FATAL_FAILURE(ExpectPhases({RopeEditPhase::Begin, RopeEditPhase::Cancel}));
    }

    TEST_F(RopeEditSessionTest, ACaptureOfTheScenesEndsTheDragWithTheOffsetOfBeforeIt) {
        ASSERT_NO_FATAL_FAILURE(LoadSeen(Format("{}{}", Peg("Left", -2, 1), Rope("Left", ""))));
        const Vec2 press = Handles()[0].position;
        ASSERT_TRUE(_session.Begin(Main(), TheRope(), RopeEnd::Start, press));
        _session.Update(Main(), press + Vec2{30.0f, 0.0f});

        ScenesWillCaptureEvent::Emit();

        EXPECT_FALSE(_session.IsActive());
        ExpectNear(TheRope().GetStart().offset, {0.0f, 0.0f, 0.0f});
        ASSERT_NO_FATAL_FAILURE(ExpectPhases({RopeEditPhase::Begin, RopeEditPhase::Change, RopeEditPhase::Cancel}));
    }

    TEST_F(RopeEditSessionTest, AbortAfterASwitchOfTheActiveSceneGivesTheOffsetBack) {
        ASSERT_NO_FATAL_FAILURE(LoadSeen(Format("{}{}", Peg("Left", -2, 1), Rope("Left", ""))));
        const Vec2 press = Handles()[0].position;
        ASSERT_TRUE(_session.Begin(Main(), TheRope(), RopeEnd::Start, press));
        _session.Update(Main(), press + Vec2{30.0f, 0.0f});
        ASSERT_TRUE(_manager->AddScene(MakeNewScene("Second"_intern, &Main())));
        _manager->SetActiveScene("Second"_intern);

        _session.Abort(_manager->GetActiveScene());

        ExpectNear(TheRope().GetStart().offset, {0.0f, 0.0f, 0.0f});
        ASSERT_NO_FATAL_FAILURE(ExpectPhases({RopeEditPhase::Begin, RopeEditPhase::Change, RopeEditPhase::Cancel}));
        EXPECT_EQ(_told.back().component, &TheRope());
    }

    TEST_F(RopeEditSessionTest, ANodeRemovedByAClientEndsTheDragAtOnce) {
        ASSERT_NO_FATAL_FAILURE(LoadSeen(Format("{}{}", Peg("Left", -2, 1), Rope("Left", ""))));
        const Vec2 press = Handles()[0].position;
        ASSERT_TRUE(_session.Begin(Main(), TheRope(), RopeEnd::Start, press));
        _session.Update(Main(), press + Vec2{30.0f, 0.0f});
        const IntrusivePtr<SceneNode> removed(&Node("Rope"));
        const IntrusivePtr<RopeComponent> rope(&TheRope());

        Main().GetRootNode().RemoveChild(removed.Get());
        SceneEvents::SceneStructureEditedEvent::Emit(&Main());

        EXPECT_FALSE(_session.IsActive());
        ASSERT_NO_FATAL_FAILURE(ExpectPhases({RopeEditPhase::Begin, RopeEditPhase::Change, RopeEditPhase::Cancel}));
        EXPECT_EQ(_told.back().node, nullptr);
        EXPECT_EQ(_told.back().component, nullptr);
        ExpectNear(rope->GetStart().offset, {1.0f, 0.0f, 0.0f});  // out of the tree nothing is written
    }

    TEST_F(RopeEditSessionTest, TheOffsetOfAJointPinMovesInTheSpaceOfTheJoint) {
        GlbBuilder builder;
        const Vector<uint8_t> file = builder.Build(R"("nodes":[{"name":"j","translation":[1,0,0],"rotation":[0,0,0.70710678,0.70710678]}])");
        WriteModel("joint.glb", String(reinterpret_cast<const char*>(file.data()), file.size()));
        constexpr StringView kDoll = R"(<node name="Doll"><components><component type="TransformComponent"/>
            <component type="ModelRendererComponent" model="physics_models/joint.glb"/></components></node>)";
        constexpr StringView kRope = R"(<node name="Rope"><components><component type="RopeComponent"><start node="Doll" joint="j"/></component></components></node>)";
        ASSERT_NO_FATAL_FAILURE(LoadSeen(Format("{}{}", kDoll, kRope)));
        ASSERT_EQ(Handles().size(), 1u);
        ExpectNear(Handles()[0].position, {430.0f, 300.0f});
        const Vec2 press = Handles()[0].position;

        ASSERT_TRUE(_session.Begin(Main(), TheRope(), RopeEnd::Start, press));
        _session.Update(Main(), press + Vec2{30.0f, 0.0f});
        _session.Finish(Main());

        // A metre along the X of the scene is the -Y of a joint turned a quarter about Z
        ExpectNear(TheRope().GetStart().offset, {0.0f, -1.0f, 0.0f});
        ExpectNear(Handles()[0].position, {460.0f, 300.0f});
    }

    TEST_F(RopeEditSessionTest, TheColliderToolDragsAPinHandleAndALockedNodeHasNone) {
        ASSERT_NO_FATAL_FAILURE(LoadSeen(Format("{}{}", Peg("Left", -2, 1), Rope("Left", ""))));
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = {800.0f, 600.0f};
        io.IniFilename = nullptr;
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
        io.ConfigInputTrickleEventQueue = false;
        {
            ViewportColliderGizmos gizmos;
            const auto frame = [&](Vec2 mouse, bool down) {
                io.AddMousePosEvent(mouse.x, mouse.y);
                io.AddMouseButtonEvent(ImGuiMouseButton_Left, down);
                return StepColliderTool(gizmos);
            };
            const Vec2 handle = Handles()[0].position;

            Node("Rope").SetEditorFlags(EditorFlags::Locked);
            frame(handle, false);
            EXPECT_FALSE(frame(handle, true));
            frame(handle, false);
            Node("Rope").SetEditorFlags(EditorFlags::None);

            EXPECT_TRUE(frame(handle, true));
            EXPECT_TRUE(gizmos.IsDragging());
            frame(handle + Vec2{30.0f, 0.0f}, true);
            frame(handle + Vec2{30.0f, 0.0f}, false);

            EXPECT_FALSE(gizmos.IsDragging());
            ExpectNear(TheRope().GetStart().offset, {1.0f, 0.0f, 0.0f});
            ASSERT_NO_FATAL_FAILURE(ExpectPhases({RopeEditPhase::Begin, RopeEditPhase::Change, RopeEditPhase::Commit}));
        }
        ImGui::DestroyContext();
    }

    TEST_F(RopeEditSessionTest, APinDragThatLosesThePointerCommitsTheLastOffset) {
        ASSERT_NO_FATAL_FAILURE(LoadSeen(Format("{}{}", Peg("Left", -2, 1), Rope("Left", ""))));
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = {800.0f, 600.0f};
        io.IniFilename = nullptr;
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
        io.ConfigInputTrickleEventQueue = false;
        {
            ViewportColliderGizmos gizmos;
            const auto step = [&] { StepColliderTool(gizmos); };
            const auto frame = [&](Vec2 mouse, bool down) {
                io.AddMousePosEvent(mouse.x, mouse.y);
                io.AddMouseButtonEvent(ImGuiMouseButton_Left, down);
                step();
            };
            const Vec2 handle = Handles()[0].position;
            frame(handle, false);
            frame(handle, true);
            frame(handle + Vec2{30.0f, 0.0f}, true);
            io.AddFocusEvent(false);
            step();

            EXPECT_FALSE(gizmos.IsDragging());
            ExpectNear(TheRope().GetStart().offset, {1.0f, 0.0f, 0.0f});
            ASSERT_NO_FATAL_FAILURE(ExpectPhases({RopeEditPhase::Begin, RopeEditPhase::Change, RopeEditPhase::Commit}));
        }
        ImGui::DestroyContext();
    }

    TEST_F(RopeEditSessionTest, AskingForTheHandlesEveryFrameAllocatesNothing) {
        // Longer than a String keeps in itself
        ASSERT_NO_FATAL_FAILURE(LoadSeen(Format("{}{}", Peg("TheHookThatTheRopeHangsFrom", -2, 1), Rope("TheHookThatTheRopeHangsFrom", ""))));
        ASSERT_EQ(Handles().size(), 1u);
        RopeComponent& rope = TheRope();

        ExpectNoAllocations([&] { EXPECT_EQ(FindRopeHandles(rope, _pathBuffer).size(), 1u); });
    }

}  // namespace BECore::Tests
