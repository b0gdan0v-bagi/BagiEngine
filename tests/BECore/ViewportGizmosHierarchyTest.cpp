// The node gizmo on nodes whose values are not the scene's own: below moved, turned, scaled and mirrored nodes, and scaled themselves. The drawn
// box has to follow the pointer while the node stores values of its parent's space.

#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/Viewport/ViewportGizmos.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 1e-2f;
        constexpr float kRingReach = 100.0f;
        constexpr float kSweep = 40.0f;

        /// What a parent does to the space of the node below it
        struct ParentCase {
            const char* name;
            float degrees;
            Vec2 scale;
            float childDegrees;
            /// The drawn box of the child turns rigidly: no uneven scale between the two turns
            bool turnsRigidly;
        };

        constexpr ParentCase kParents[] = {{"moved", 0.0f, {1.0f, 1.0f}, 15.0f, true},         {"turned", 30.0f, {1.0f, 1.0f}, 15.0f, true},
                                           {"scaled", 30.0f, {2.0f, 2.0f}, 15.0f, true},       {"unevenly scaled", 30.0f, {2.0f, 3.0f}, 0.0f, false},
                                           {"mirrored", 30.0f, {-2.0f, 2.0f}, 15.0f, true},    {"upside down", 0.0f, {1.0f, -1.0f}, 15.0f, true},
                                           {"turned round", 20.0f, {-1.0f, -1.0f}, 0.0f, true}};

        class PhaseRecorder : public SubscriptionHolder {
        public:
            PhaseRecorder() {
                Subscribe<NodeTransformEditEvent, &PhaseRecorder::OnEdit>(this);
            }

            NodeTransformEditPhase last = NodeTransformEditPhase::Begin;

        private:
            void OnEdit(const NodeTransformEditEvent& event) {
                last = event.phase;
            }
        };

        class ViewportGizmosHierarchyTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            /// A fresh scene with "Parent" and below it "Child"
            void Build(const ParentCase& setup) {
                _scene = New<Scene>();
                _scene->Initialize();
                _parent = _scene->CreateNode("Parent"_intern, nullptr);
                _parent->SetGenerated(false);  // authored, as a gizmo moves no node made at run time
                const auto above = AddNodeBox(*_parent, {100.0f, 50.0f, 200.0f, 100.0f});
                above->SetRotationDegrees(setup.degrees);
                above->SetScale2D(setup.scale);
                _child = _scene->CreateNode("Child"_intern, _parent.Get());
                _child->SetGenerated(false);
                AddNodeBox(*_child, {20.0f, 10.0f, 40.0f, 20.0f})->SetRotationDegrees(setup.childDegrees);
                Require(_child->FindRect()).SetPivot({0.25f, 0.5f});
            }

            [[nodiscard]] static NodeBox::Corners CornersOf(const SceneNode& node) {
                const Optional<NodeBox> box = FindNodeBox(node);
                if (!box) {
                    ADD_FAILURE() << "no box of " << node.GetName().CStr();
                    return {};
                }
                return box->GetCorners();
            }

            [[nodiscard]] static bool HasCorner(const NodeBox::Corners& corners, Vec2 point) {
                for (const Vec2& corner : corners) {
                    if (std::abs(corner.x - point.x) < kTolerance && std::abs(corner.y - point.y) < kTolerance) {
                        return true;
                    }
                }
                return false;
            }

            static void ExpectPoint(Vec2 expected, Vec2 actual) {
                EXPECT_NEAR(expected.x, actual.x, kTolerance);
                EXPECT_NEAR(expected.y, actual.y, kTolerance);
            }

            bool Begin(GizmoEditSession& session, SceneNode& node, Gizmo::Tool tool, Gizmo::Handle handle, Vec2 point) {
                _nodes = {&node};
                _items = {ItemOf(node)};
                return session.Begin(*_scene, {_nodes.data(), _nodes.size()}, {_items.data(), _items.size()}, tool, Gizmo::Space::World, handle, point, Gizmo::SnapSettings{});
            }

            /// A drag of the corner handle @p index by @p travel: that corner follows the pointer and the opposite one stays
            void DragCorner(SceneNode& node, size_t index, Vec2 travel) {
                const Gizmo::Quad quad = Gizmo::TurnedQuad(ItemOf(node));
                const Vec2 grabbed = quad[index];
                const Vec2 opposite = quad[(index + 2) % quad.size()];
                ASSERT_TRUE(HasCorner(CornersOf(node), grabbed));
                ASSERT_TRUE(HasCorner(CornersOf(node), opposite));
                const auto handle = static_cast<Gizmo::Handle>(static_cast<size_t>(Gizmo::Handle::Corner0) + index);
                GizmoEditSession session;
                ASSERT_TRUE(Begin(session, node, Gizmo::Tool::Scale, handle, grabbed));

                session.Update(*_scene, grabbed + travel, false, false);
                session.Finish(*_scene);

                EXPECT_TRUE(HasCorner(CornersOf(node), grabbed + travel));
                EXPECT_TRUE(HasCorner(CornersOf(node), opposite));
            }

            IntrusivePtr<Scene> _scene;
            IntrusivePtr<SceneNode> _parent;
            IntrusivePtr<SceneNode> _child;
            Vector<SceneNode*> _nodes;
            Vector<Gizmo::Item> _items;
        };

    }  // namespace

    TEST_F(ViewportGizmosHierarchyTest, AMoveTakesTheDrawnBoxAlongWithThePointer) {
        for (const ParentCase& setup : kParents) {
            SCOPED_TRACE(setup.name);
            Build(setup);
            const NodeBox::Corners before = CornersOf(*_child);
            const NodeGeometry parent = GeometryOf(*_parent);
            const NodeGeometry stored = GeometryOf(*_child);
            const Vec2 travel{13.0f, -7.0f};
            GizmoEditSession session;
            ASSERT_TRUE(Begin(session, *_child, Gizmo::Tool::Translate, Gizmo::Handle::Free, {}));

            session.Update(*_scene, travel * 3.0f, false, false);
            session.Update(*_scene, travel, false, false);
            session.Finish(*_scene);

            const NodeBox::Corners after = CornersOf(*_child);
            for (size_t i = 0; i < after.size(); ++i) {
                ExpectPoint(before[i] + travel, after[i]);
            }
            EXPECT_EQ(GeometryOf(*_parent), parent);
            EXPECT_EQ(GeometryOf(*_child).rotation, stored.rotation);
            EXPECT_EQ(GeometryOf(*_child).size, stored.size);
        }
    }

    TEST_F(ViewportGizmosHierarchyTest, ATurnTurnsTheDrawnBoxTheWayThePointerGoesAlsoUnderAMirror) {
        for (const ParentCase& setup : kParents) {
            if (!setup.turnsRigidly) {
                continue;
            }
            SCOPED_TRACE(setup.name);
            Build(setup);
            const NodeBox::Corners before = CornersOf(*_child);
            const Vec2 pivot = Gizmo::PivotPoint(ItemOf(*_child));
            const Vec2 start = pivot + Vec2{kRingReach, 0.0f};
            GizmoEditSession session;
            ASSERT_TRUE(Begin(session, *_child, Gizmo::Tool::Rotate, Gizmo::Handle::Ring, start));

            session.Update(*_scene, Gizmo::TurnAbout(start, pivot, kSweep), false, false);
            session.Finish(*_scene);

            const NodeBox::Corners after = CornersOf(*_child);
            for (size_t i = 0; i < after.size(); ++i) {
                ExpectPoint(Gizmo::TurnAbout(before[i], pivot, kSweep), after[i]);
            }
        }
    }

    TEST_F(ViewportGizmosHierarchyTest, AResizeMovesTheGrabbedCornerWithThePointerAndLeavesTheScales) {
        for (const ParentCase& setup : kParents) {
            SCOPED_TRACE(setup.name);
            Build(setup);
            const Vec2 parentScale = Require(_parent->FindTransform()).GetScale2D();
            const NodeGeometry parent = GeometryOf(*_parent);

            ASSERT_NO_FATAL_FAILURE(DragCorner(*_child, 2, {25.0f, 15.0f}));

            EXPECT_EQ(GeometryOf(*_parent), parent);
            EXPECT_EQ(Require(_parent->FindTransform()).GetScale2D(), parentScale);
            EXPECT_EQ(Require(_child->FindTransform()).GetScale2D(), (Vec2{1.0f, 1.0f}));
        }
    }

    TEST_F(ViewportGizmosHierarchyTest, AResizeOfAScaledNodeWritesTheSizeDividedByItsScale) {
        Build(kParents[0]);
        TransformComponent& transform = Require(_parent->FindTransform());
        transform.SetScale2D({2.0f, -4.0f});
        const float width = ItemOf(*_parent).width;

        ASSERT_NO_FATAL_FAILURE(DragCorner(*_parent, 2, {30.0f, 20.0f}));

        EXPECT_EQ(transform.GetScale2D(), (Vec2{2.0f, -4.0f}));
        EXPECT_NEAR(Require(_parent->FindRect()).GetSize().x, (width + 30.0f) / 2.0f, kTolerance);
        EXPECT_NEAR(Require(_parent->FindRect()).GetSize().y, (400.0f + 20.0f) / 4.0f, kTolerance);
    }

    TEST_F(ViewportGizmosHierarchyTest, ASelectedNodeBelowASelectedOneIsLeftOutAndMovesWithIt) {
        Build(kParents[2]);
        const auto group = _scene->CreateNode("Group"_intern, _child.Get());
        const auto deep = _scene->CreateNode("Deep"_intern, group.Get());
        group->SetGenerated(false);
        deep->SetGenerated(false);
        AddNodeBox(*deep, {1.0f, 2.0f, 3.0f, 4.0f});
        const Vector<SceneNode*> live{deep.Get(), _child.Get(), _parent.Get()};
        const NodeGeometry child = GeometryOf(*_child);
        const NodeBox::Corners before = CornersOf(*_child);

        CollectMovable({live.data(), live.size()}, _nodes, _items);

        ASSERT_EQ(_nodes, (Vector<SceneNode*>{_parent.Get()}));
        ASSERT_EQ(_items.size(), 1u);
        GizmoEditSession session;
        ASSERT_TRUE(
            session.Begin(*_scene, {_nodes.data(), _nodes.size()}, {_items.data(), _items.size()}, Gizmo::Tool::Translate, Gizmo::Space::World, Gizmo::Handle::Free, {}, Gizmo::SnapSettings{}));
        session.Update(*_scene, {10.0f, 0.0f}, false, false);
        session.Finish(*_scene);
        EXPECT_EQ(GeometryOf(*_child), child);
        ExpectPoint(before[0] + Vec2{10.0f, 0.0f}, CornersOf(*_child)[0]);

        // A locked node stays where it is, so the one below it is moved on its own
        _parent->SetEditorFlags(EditorFlags::Locked);
        CollectMovable({live.data(), live.size()}, _nodes, _items);
        EXPECT_EQ(_nodes, (Vector<SceneNode*>{_child.Get()}));
    }

    TEST_F(ViewportGizmosHierarchyTest, ACancelAndADragBackToTheStartGiveTheStoredValuesBackToTheBit) {
        Build({"awkward", 37.0f, {1.7f, 0.3f}, 13.3f, false});
        TransformComponent& transform = Require(_child->FindTransform());
        transform.SetPosition2D({0.1f, 0.2f});
        const NodeGeometry stored = GeometryOf(*_child);
        PhaseRecorder recorder;
        GizmoEditSession session;
        ASSERT_TRUE(Begin(session, *_child, Gizmo::Tool::Translate, Gizmo::Handle::Free, {}));
        session.Update(*_scene, {40.0f, 3.0f}, false, false);
        ASSERT_NE(GeometryOf(*_child), stored);

        session.Abort(_scene.Get());

        EXPECT_EQ(GeometryOf(*_child), stored);

        const Vec2 pivot = Gizmo::PivotPoint(ItemOf(*_child));
        const Vec2 start = pivot + Vec2{kRingReach, 0.0f};
        ASSERT_TRUE(Begin(session, *_child, Gizmo::Tool::Rotate, Gizmo::Handle::Ring, start));
        session.Update(*_scene, Gizmo::TurnAbout(start, pivot, kSweep), false, false);
        ASSERT_NE(GeometryOf(*_child).rotation, stored.rotation);
        session.Update(*_scene, start, false, false);
        session.Finish(*_scene);

        EXPECT_EQ(GeometryOf(*_child), stored);
        EXPECT_EQ(recorder.last, NodeTransformEditPhase::Cancel);
    }

    TEST_F(ViewportGizmosHierarchyTest, ACancelGivesBackARotationThatDegreesDoNotSay) {
        Build(kParents[1]);
        TransformComponent& transform = Require(_child->FindTransform());
        transform.SetRotation({0.5f, 0.0f, 0.5f, 0.5f});
        const Vec2 pivot = Gizmo::PivotPoint(ItemOf(*_child));
        const Vec2 start = pivot + Vec2{kRingReach, 0.0f};
        GizmoEditSession session;
        ASSERT_TRUE(Begin(session, *_child, Gizmo::Tool::Rotate, Gizmo::Handle::Ring, start));
        session.Update(*_scene, Gizmo::TurnAbout(start, pivot, kSweep), false, false);

        session.Abort(_scene.Get());

        EXPECT_EQ(transform.GetRotation(), (Quat{0.5f, 0.0f, 0.5f, 0.5f}));
    }

    TEST_F(ViewportGizmosHierarchyTest, ANodeBelowAFlattenedOneDoesNotMove) {
        Build({"flat", 0.0f, {0.0f, 1.0f}, 0.0f, false});
        const NodeGeometry stored = GeometryOf(*_child);
        PhaseRecorder recorder;
        GizmoEditSession session;
        ASSERT_TRUE(Begin(session, *_child, Gizmo::Tool::Translate, Gizmo::Handle::Free, {}));

        session.Update(*_scene, {10.0f, 10.0f}, false, false);
        session.Finish(*_scene);

        EXPECT_EQ(GeometryOf(*_child), stored);
        EXPECT_EQ(recorder.last, NodeTransformEditPhase::Cancel);
    }

    TEST_F(ViewportGizmosHierarchyTest, TheScaleToolLeavesANodeWithoutARectWhereItIs) {
        Build(kParents[2]);
        _child->RemoveComponent("RectComponent"_intern);
        const NodeGeometry stored = GeometryOf(*_child);
        const Vec2 corner = Gizmo::PivotPoint(ItemOf(*_child));
        PhaseRecorder recorder;
        GizmoEditSession session;
        ASSERT_TRUE(Begin(session, *_child, Gizmo::Tool::Scale, Gizmo::Handle::Corner0, corner));

        session.Update(*_scene, corner + Vec2{-30.0f, -30.0f}, false, false);
        session.Finish(*_scene);

        EXPECT_EQ(GeometryOf(*_child), stored);
        EXPECT_EQ(_child->FindRect(), nullptr);
        EXPECT_EQ(recorder.last, NodeTransformEditPhase::Cancel);
    }

}  // namespace BECore::Tests
