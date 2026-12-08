#include "TransformHierarchyTest.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Generated/TransformHierarchyTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    void PlacesSeenOnAttachComponent::OnAttached() {
        if (const TransformComponent* const transform = GetNode().FindTransform()) {
            own = transform->GetWorldPlacement().corner;
        }
        if (!GetNode().GetChildren().empty()) {
            child = Require(GetNode().GetChildren().front()->FindTransform()).GetWorldPlacement().corner;
        }
    }

    namespace {

        constexpr float kTolerance = 1e-3f;
        constexpr float kQuarterTurn = 90.0f;
        constexpr int kWarmFrames = 3;

        IntrusivePtr<Scene> MakeScene() {
            EngineEnvironment::EnsureCoreServices();
            auto scene = New<Scene>();
            scene->Initialize();
            return scene;
        }

        IntrusivePtr<SceneNode> AddBoxed(Scene& scene, SceneNode* parent, const char* name, const Rect& box) {
            auto node = scene.CreateNode(PoolString::Intern(name), parent);
            AddNodeBox(*node, box);
            return node;
        }

        /// A node without a transform: those below it are measured from the node above it
        IntrusivePtr<SceneNode> AddGroup(Scene& scene, SceneNode* parent) {
            return scene.CreateNode("Group"_intern, parent);
        }

        TransformComponent& TransformOf(const SceneNode& node) {
            return Require(node.FindTransform());
        }

        RectComponent& RectOf(const SceneNode& node) {
            return Require(node.FindRect());
        }

        /// The top left corner of the unturned box of @p node and its turn, both in the scene
        void ExpectAt(const SceneNode& node, Vec2 corner, float degrees = 0.0f) {
            const TransformPlacement place = TransformOf(node).GetWorldPlacement();
            EXPECT_NEAR(place.corner.x, corner.x, kTolerance) << node.GetName().CStr();
            EXPECT_NEAR(place.corner.y, corner.y, kTolerance) << node.GetName().CStr();
            EXPECT_NEAR(place.rotationDegrees, degrees, kTolerance) << node.GetName().CStr();
        }

        void ExpectCorners(const NodeBox& box, const NodeBox& expected) {
            const NodeBox::Corners actual = box.GetCorners();
            const NodeBox::Corners wanted = expected.GetCorners();
            for (size_t index = 0; index < actual.size(); ++index) {
                EXPECT_NEAR(actual[index].x, wanted[index].x, kTolerance) << index;
                EXPECT_NEAR(actual[index].y, wanted[index].y, kTolerance) << index;
            }
        }

        /// Writes a number into a field by its name, as reflection does: past the setters, and with no hook called
        void WriteByName(IComponent& component, StringView field, double value) {
            ASSERT_TRUE(SetProperty(TypedRef::Of(component), field, PropertyValue(std::in_place_type<double>, value)).has_value());
        }

        /// The corners of the box of @p node in the scene, in box space order: top left, top right, bottom right, bottom left
        void ExpectCornersAt(const SceneNode& node, const NodeBox::Corners& wanted) {
            const Optional<NodeBox> box = FindNodeBox(node);
            ASSERT_TRUE(box) << node.GetName().CStr();
            const NodeBox::Corners actual = box->GetCorners();
            for (size_t index = 0; index < actual.size(); ++index) {
                EXPECT_NEAR(actual[index].x, wanted[index].x, kTolerance) << node.GetName().CStr() << " " << index;
                EXPECT_NEAR(actual[index].y, wanted[index].y, kTolerance) << node.GetName().CStr() << " " << index;
            }
        }

        /// The values of the box of @p node: the upright rect, its turn and its mirror
        void ExpectBox(const SceneNode& node, const Rect& upright, float degrees = 0.0f, bool flipX = false, bool flipY = false) {
            const NodeBoxValues box = ReadNodeBox(TransformOf(node), node.FindRect());
            EXPECT_NEAR(box.rect.x, upright.x, kTolerance) << node.GetName().CStr();
            EXPECT_NEAR(box.rect.y, upright.y, kTolerance) << node.GetName().CStr();
            EXPECT_NEAR(box.rect.w, upright.w, kTolerance) << node.GetName().CStr();
            EXPECT_NEAR(box.rect.h, upright.h, kTolerance) << node.GetName().CStr();
            EXPECT_NEAR(box.rotationDegrees, degrees, kTolerance) << node.GetName().CStr();
            EXPECT_EQ(box.flipX, flipX) << node.GetName().CStr();
            EXPECT_EQ(box.flipY, flipY) << node.GetName().CStr();
        }

        /// A node of @p text, read as a load reads it: in no scene yet
        IntrusivePtr<SceneNode> Load(const char* text) {
            pugi::xml_document document;
            document.load_string(text);
            return DeserializeNode(document.document_element(), "TransformHierarchyTest");
        }

        /// "Parent" 80 x 40 at the origin, a node without a transform under it and under that "Child" 4 x 4 at its parent's corner
        class TransformHierarchyTest : public ::testing::Test {
        protected:
            void SetUp() override {
                _scene = MakeScene();
                _parent = AddBoxed(*_scene, nullptr, "Parent", {0.0f, 0.0f, 80.0f, 40.0f});
                _group = AddGroup(*_scene, _parent.Get());
                _child = AddBoxed(*_scene, _group.Get(), "Child", {0.0f, 0.0f, 4.0f, 4.0f});
            }

            IntrusivePtr<Scene> _scene;
            IntrusivePtr<SceneNode> _parent;
            IntrusivePtr<SceneNode> _group;
            IntrusivePtr<SceneNode> _child;
        };

        /// The same nodes, drawn: the parent turned, the child with a quad and a "Sibling" beside the parent, a few frames in
        class TransformHierarchyDrawTest : public TransformHierarchyTest {
        protected:
            void SetUp() override {
                _renderer = New<RecordingRenderer>();
                CoreManager::GetRendererManager().SetRenderer(_renderer);
                TransformHierarchyTest::SetUp();
                TransformOf(*_parent).SetPosition2D({100.0f, 100.0f});
                TransformOf(*_parent).SetRotationDegrees(30.0f);
                _child->AddComponent(New<QuadRendererComponent>());
                AddBoxed(*_scene, nullptr, "Sibling", {300.0f, 100.0f, 10.0f, 10.0f})->AddComponent(New<QuadRendererComponent>());
                for (int i = 0; i < kWarmFrames; ++i) {
                    Frame();
                }
            }

            void TearDown() override {
                _scene.Reset();
                CoreManager::GetRendererManager().SetRenderer({});
            }

            void Frame() {
                _renderer->ClearCalls();
                _scene->Draw();
                _renderer->TakeRenderCounters();
            }

            IntrusivePtr<RecordingRenderer> _renderer;
        };

    }  // namespace

    TEST_F(TransformHierarchyTest, UnderUnturnedNodesTheBoxStandsAtTheSumOfThePositions) {
        TransformOf(*_parent).SetPosition2D({100.25f, 50.0f});
        TransformOf(*_child).SetPosition2D({3.0f, 4.5f});
        TransformOf(*_child).SetRotationDegrees(30.0f);

        const NodeBoxValues box = ReadNodeBox(TransformOf(*_child), _child->FindRect());

        EXPECT_EQ(box.rect.x, 103.25f);
        EXPECT_EQ(box.rect.y, 54.5f);
        EXPECT_EQ(box.rotationDegrees, 30.0f);
    }

    TEST_F(TransformHierarchyTest, ANodeWithNothingAboveKeepsItsOwnNumbersToTheBit) {
        TransformOf(*_parent).SetPosition2D({0.1f, 167.3f});
        TransformOf(*_parent).SetRotationDegrees(33.3f);

        const NodeBoxValues box = ReadNodeBox(TransformOf(*_parent), _parent->FindRect());

        EXPECT_EQ(box.rect.x, 0.1f);
        EXPECT_EQ(box.rect.y, 167.3f);
        EXPECT_EQ(box.rotationDegrees, 33.3f);
        const Optional<NodeBox> found = FindNodeBox(*_parent);
        ASSERT_TRUE(found);
        const NodeBox::Corners corners = found->GetCorners();
        const NodeBox::Corners own = NodeBox(box.rect, box.rotationDegrees, box.pivot).GetCorners();
        EXPECT_EQ(corners[0].x, own[0].x);
        EXPECT_EQ(corners[2].y, own[2].y);
    }

    TEST_F(TransformHierarchyTest, ANodeTurnsWithTheNodesAboveItAboutTheirPivots) {
        TransformOf(*_parent).SetPosition2D({100.0f, 100.0f});
        TransformOf(*_parent).SetRotationDegrees(kQuarterTurn);
        TransformOf(*_child).SetPosition2D({-25.0f, 15.0f});
        RectOf(*_child).SetSize({20.0f, 10.0f});
        const auto tip = AddBoxed(*_scene, _child.Get(), "Tip", {155.0f, -55.0f, 6.0f, 6.0f});
        RectOf(*tip).SetPivot({0.0f, 0.0f});
        TransformOf(*tip).SetRotationDegrees(-kQuarterTurn);

        ExpectAt(*tip, {200.0f, 210.0f});
        ExpectAt(*_child, {130.0f, 60.0f}, kQuarterTurn);
        const Optional<NodeBox> found = FindNodeBox(*_child);
        ASSERT_TRUE(found);
        ExpectCorners(*found, NodeBox({130.0f, 60.0f, 20.0f, 10.0f}, kQuarterTurn, {0.5f, 0.5f}));
    }

    TEST_F(TransformHierarchyTest, EveryWriteOfASetterShowsInTheNodesBelow) {
        ExpectAt(*_child, {0.0f, 0.0f});

        TransformOf(*_parent).SetPosition2D({10.0f, 20.0f});
        ExpectAt(*_child, {10.0f, 20.0f});
        TransformOf(*_parent).SetPosition2D({0.0f, 0.0f});
        TransformOf(*_parent).SetRotationDegrees(kQuarterTurn);
        ExpectAt(*_child, {56.0f, -20.0f}, kQuarterTurn);
        RectOf(*_parent).SetSize({100.0f, 40.0f});
        ExpectAt(*_child, {66.0f, -30.0f}, kQuarterTurn);
        RectOf(*_parent).SetPivot({0.0f, 0.0f});
        ExpectAt(*_child, {-4.0f, 0.0f}, kQuarterTurn);
        // Under a turned node the corner of a box depends on its own pivot too
        RectOf(*_child).SetSize({8.0f, 8.0f});
        ExpectAt(*_child, {-8.0f, 0.0f}, kQuarterTurn);
        RectOf(*_child).SetPivot({0.0f, 0.0f});
        ExpectAt(*_child, {0.0f, 0.0f}, kQuarterTurn);
        TransformOf(*_parent).SetRotationDegrees(0.0f);
        TransformOf(*_child).SetPosition2D({1.0f, 2.0f});
        ExpectAt(*_child, {1.0f, 2.0f});
    }

    TEST_F(TransformHierarchyTest, AWriteAboveShowsAfterTheNodeBetweenWasReadAlone) {
        const auto grandChild = AddBoxed(*_scene, _child.Get(), "GrandChild", {1.0f, 1.0f, 2.0f, 2.0f});
        ExpectAt(*grandChild, {1.0f, 1.0f});

        TransformOf(*_parent).SetPosition2D({10.0f, 0.0f});
        ExpectAt(*_child, {10.0f, 0.0f});
        TransformOf(*_parent).SetPosition2D({20.0f, 0.0f});

        ExpectAt(*grandChild, {21.0f, 1.0f});
    }

    TEST_F(TransformHierarchyTest, AWriteByNameShowsOnceTheComponentIsTold) {
        ExpectAt(*_child, {0.0f, 0.0f});

        WriteByName(TransformOf(*_parent), "x", 7.0);
        TransformOf(*_parent).OnPropertyWritten("x");
        ExpectAt(*_child, {7.0f, 0.0f});
        WriteByName(TransformOf(*_parent), "y", 3.0);
        TransformOf(*_parent).Initialize();
        ExpectAt(*_child, {7.0f, 3.0f});

        TransformOf(*_parent).SetPosition2D({0.0f, 0.0f});
        TransformOf(*_parent).SetRotationDegrees(kQuarterTurn);
        ExpectAt(*_child, {56.0f, -20.0f}, kQuarterTurn);
        WriteByName(RectOf(*_parent), "width", 100.0);
        RectOf(*_parent).OnPropertyWritten("width");
        ExpectAt(*_child, {66.0f, -30.0f}, kQuarterTurn);
        WriteByName(RectOf(*_parent), "width", 80.0);
        RectOf(*_parent).Initialize();
        ExpectAt(*_child, {56.0f, -20.0f}, kQuarterTurn);
    }

    TEST_F(TransformHierarchyTest, ATransformThatComesOrGoesBetweenChangesWhatTheNodesBelowAreMeasuredFrom) {
        TransformOf(*_parent).SetPosition2D({10.0f, 20.0f});
        TransformOf(*_child).SetPosition2D({1.0f, 2.0f});
        ExpectAt(*_child, {11.0f, 22.0f});

        const auto between = New<TransformComponent>();
        between->SetPosition2D({100.0f, 0.0f});
        _group->AddComponent(between);
        ExpectAt(*_child, {111.0f, 22.0f});
        const auto replacement = New<TransformComponent>();
        replacement->SetPosition2D({200.0f, 0.0f});
        _group->AddComponent(replacement);
        ExpectAt(*_child, {211.0f, 22.0f});
        _group->RemoveComponent("TransformComponent"_intern);
        ExpectAt(*_child, {11.0f, 22.0f});
        // The removed one has no node any more
        EXPECT_EQ(replacement->GetWorldPlacement().corner.x, 200.0f);
        _group->InsertComponent(replacement, 0);
        ExpectAt(*_child, {211.0f, 22.0f});

        _parent->RemoveComponent("TransformComponent"_intern);
        ExpectAt(*_child, {201.0f, 2.0f});
    }

    TEST_F(TransformHierarchyTest, ARectThatComesOrGoesMovesWhatTurnsAboutItsPivot) {
        TransformOf(*_parent).SetRotationDegrees(kQuarterTurn);
        ExpectAt(*_child, {56.0f, -20.0f}, kQuarterTurn);

        const IntrusivePtr<RectComponent> rect = _parent->GetComponent<RectComponent>();
        _parent->RemoveComponent("RectComponent"_intern);
        ExpectAt(*_child, {-4.0f, 0.0f}, kQuarterTurn);
        _parent->InsertComponent(rect, 1);
        ExpectAt(*_child, {56.0f, -20.0f}, kQuarterTurn);
        _child->RemoveComponent("RectComponent"_intern);
        ExpectAt(*_child, {60.0f, -20.0f}, kQuarterTurn);
        const auto added = New<RectComponent>();
        added->SetSize({4.0f, 4.0f});
        _child->AddComponent(added);
        ExpectAt(*_child, {56.0f, -20.0f}, kQuarterTurn);
    }

    TEST_F(TransformHierarchyTest, AMovedNodeStandsUnderItsNewParent) {
        const auto other = AddBoxed(*_scene, nullptr, "Other", {200.0f, 0.0f, 10.0f, 10.0f});
        TransformOf(*_parent).SetPosition2D({10.0f, 0.0f});
        const auto grandChild = AddBoxed(*_scene, _child.Get(), "GrandChild", {3.0f, 4.0f, 2.0f, 2.0f});
        ExpectAt(*grandChild, {13.0f, 4.0f});

        ASSERT_TRUE(_scene->MoveNode(*_child, other.Get()));
        ExpectAt(*grandChild, {203.0f, 4.0f});
        ASSERT_TRUE(_scene->MoveNode(*_child, nullptr));
        ExpectAt(*grandChild, {3.0f, 4.0f});
        ASSERT_TRUE(_scene->MoveNode(*_child, _group.Get()));
        ExpectAt(*grandChild, {13.0f, 4.0f});
    }

    TEST_F(TransformHierarchyTest, ARemovedSubtreeIsMeasuredFromItsOwnTop) {
        TransformOf(*_parent).SetPosition2D({10.0f, 0.0f});
        TransformOf(*_child).SetPosition2D({1.0f, 2.0f});
        const auto grandChild = AddBoxed(*_scene, _child.Get(), "GrandChild", {3.0f, 4.0f, 2.0f, 2.0f});
        ExpectAt(*grandChild, {14.0f, 6.0f});

        _group->RemoveChild(_child.Get());
        ExpectAt(*grandChild, {4.0f, 6.0f});
        ExpectAt(*_child, {1.0f, 2.0f});
        TransformOf(*_child).SetPosition2D({5.0f, 5.0f});
        ExpectAt(*grandChild, {8.0f, 9.0f});
    }

    TEST_F(TransformHierarchyTest, ANodeThatOutlivesItsParentIsMeasuredFromItself) {
        TransformOf(*_parent).SetPosition2D({10.0f, 0.0f});
        TransformOf(*_child).SetPosition2D({1.0f, 2.0f});
        ExpectAt(*_child, {11.0f, 2.0f});

        _scene.Reset();
        _parent.Reset();
        _group.Reset();

        ExpectAt(*_child, {1.0f, 2.0f});
    }

    TEST_F(TransformHierarchyTest, ANodeThatEntersTheSceneStandsUnderItsParentFromTheFirstAttach) {
        TransformOf(*_parent).SetPosition2D({10.0f, 20.0f});
        const auto loaded = Load(R"(<node name="Loaded"><components>
  <component type="TransformComponent" x="1" y="2"/>
  <component type="PlacesSeenOnAttachComponent"/>
</components><children><node name="Inner"><components><component type="TransformComponent" x="3" y="4"/><component type="PlacesSeenOnAttachComponent"/></components></node></children></node>)");
        ASSERT_TRUE(loaded);
        const SceneNode& inner = *loaded->GetChildren().front();
        ExpectAt(*loaded, {1.0f, 2.0f});
        ExpectAt(inner, {3.0f, 4.0f});

        ASSERT_TRUE(_scene->InsertNode(loaded, _group.Get()));

        const PlacesSeenOnAttachComponent& outer = Require(loaded->GetComponent<PlacesSeenOnAttachComponent>().Get());
        EXPECT_EQ(Require(outer.own).x, 11.0f);
        EXPECT_EQ(Require(outer.child).x, 14.0f);
        EXPECT_EQ(Require(Require(inner.GetComponent<PlacesSeenOnAttachComponent>().Get()).own).y, 26.0f);
        ExpectAt(inner, {14.0f, 26.0f});
        const auto copy = _scene->DuplicateNode(*loaded);
        ASSERT_TRUE(copy);
        ExpectAt(*copy->GetChildren().front(), {14.0f, 26.0f});
    }

    TEST_F(TransformHierarchyTest, ANodeInNoSceneIsComposedAtEveryRead) {
        const auto loaded = Load(R"(<node name="Loaded"><components><component type="TransformComponent" x="1"/></components></node>)");
        ASSERT_TRUE(loaded);
        const IntrusivePtr<TransformComponent> transform = loaded->GetComponent<TransformComponent>();
        EXPECT_EQ(transform->GetWorldPlacement().corner.x, 1.0f);

        WriteByName(*transform, "x", 5.0);

        EXPECT_EQ(transform->GetWorldPlacement().corner.x, 5.0f);
    }

    TEST_F(TransformHierarchyTest, AScaleStretchesABoxAboutItsPivot) {
        const auto node = AddBoxed(*_scene, nullptr, "Scaled", {10.0f, 20.0f, 40.0f, 20.0f});

        TransformOf(*node).SetScale2D({2.0f, 3.0f});

        ExpectBox(*node, {-10.0f, 0.0f, 80.0f, 60.0f});
        ExpectCornersAt(*node, {Vec2{-10.0f, 0.0f}, Vec2{70.0f, 0.0f}, Vec2{70.0f, 60.0f}, Vec2{-10.0f, 60.0f}});
        // The size is that of the box: the scale is the world's
        const Optional<NodeBox> stretched = FindNodeBox(*node);
        ASSERT_TRUE(stretched);
        EXPECT_EQ(stretched->GetSize(), (Vec2{40.0f, 20.0f}));
        TransformOf(*node).SetRotationDegrees(kQuarterTurn);
        ExpectBox(*node, {-10.0f, 0.0f, 80.0f, 60.0f}, kQuarterTurn);
        ExpectCornersAt(*node, {Vec2{60.0f, -10.0f}, Vec2{60.0f, 70.0f}, Vec2{0.0f, 70.0f}, Vec2{0.0f, -10.0f}});
    }

    TEST_F(TransformHierarchyTest, TheNodesBelowAreStretchedWithTheirPlaces) {
        TransformOf(*_parent).SetPosition2D({100.0f, 100.0f});
        RectOf(*_parent).SetPivot({0.0f, 0.0f});
        TransformOf(*_child).SetPosition2D({10.0f, 5.0f});
        ExpectBox(*_child, {110.0f, 105.0f, 4.0f, 4.0f});

        TransformOf(*_parent).SetScale2D({2.0f, 2.0f});

        ExpectBox(*_child, {120.0f, 110.0f, 8.0f, 8.0f});
        const auto grandChild = AddBoxed(*_scene, _child.Get(), "GrandChild", {1.0f, 1.0f, 2.0f, 2.0f});
        TransformOf(*grandChild).SetScale2D({0.5f, 1.0f});
        // About its own centre, which the scale above takes from (12, 7) to (124, 114)
        ExpectBox(*grandChild, {123.0f, 112.0f, 2.0f, 4.0f});
    }

    TEST_F(TransformHierarchyTest, AnUnevenScaleAboveATurnShearsTheBox) {
        RectOf(*_parent).SetPivot({0.0f, 0.0f});
        TransformOf(*_parent).SetScale2D({2.0f, 1.0f});
        RectOf(*_child).SetSize({10.0f, 10.0f});

        TransformOf(*_child).SetRotationDegrees(45.0f);

        // A diamond about (5, 5), twice as wide
        constexpr float kHalfDiagonal = 7.0710678f;
        ExpectCornersAt(*_child, {Vec2{10.0f, 5.0f - kHalfDiagonal}, Vec2{10.0f + 2.0f * kHalfDiagonal, 5.0f}, Vec2{10.0f, 5.0f + kHalfDiagonal}, Vec2{10.0f - 2.0f * kHalfDiagonal, 5.0f}});
    }

    TEST_F(TransformHierarchyTest, ANegativeScaleMirrorsTheBoxWhereItsPivotHoldsIt) {
        const auto node = AddBoxed(*_scene, nullptr, "Mirrored", {100.0f, 100.0f, 40.0f, 20.0f});
        RectOf(*node).SetPivot({0.0f, 0.0f});

        TransformOf(*node).SetScale2D({-1.0f, 1.0f});

        ExpectBox(*node, {60.0f, 100.0f, 40.0f, 20.0f}, 0.0f, true, false);
        EXPECT_EQ(ReadNodeBox(TransformOf(*node), node->FindRect()).pivot, (Vec2{1.0f, 0.0f}));
        ExpectCornersAt(*node, {Vec2{100.0f, 100.0f}, Vec2{60.0f, 100.0f}, Vec2{60.0f, 120.0f}, Vec2{100.0f, 120.0f}});
        TransformOf(*node).SetScale2D({-1.0f, -1.0f});
        ExpectBox(*node, {60.0f, 80.0f, 40.0f, 20.0f}, 0.0f, true, true);
    }

    TEST_F(TransformHierarchyTest, AMirrorUnderOtherNodesIsSaidWithTheSmallerTurn) {
        TransformOf(*_parent).SetPosition2D({100.0f, 100.0f});
        TransformOf(*_parent).SetScale2D({-1.0f, 1.0f});
        // Mirrored about the parent's centre (140, 120): the child at its left edge is at its right one
        ExpectBox(*_child, {176.0f, 100.0f, 4.0f, 4.0f}, 0.0f, true, false);

        TransformOf(*_parent).SetScale2D({1.0f, -1.0f});
        ExpectBox(*_child, {100.0f, 136.0f, 4.0f, 4.0f}, 0.0f, false, true);

        TransformOf(*_child).SetRotationDegrees(30.0f);
        ExpectBox(*_child, {100.0f, 136.0f, 4.0f, 4.0f}, -30.0f, false, true);
    }

    TEST_F(TransformHierarchyTest, AScaleOfZeroFlattensTheBoxAndThoseBelow) {
        RectOf(*_parent).SetPivot({0.0f, 0.0f});

        TransformOf(*_parent).SetScale2D({0.0f, 1.0f});

        for (const SceneNode* node : {_parent.Get(), _child.Get()}) {
            EXPECT_TRUE(ReadNodeBox(TransformOf(*node), node->FindRect()).flat) << node->GetName().CStr();
            const Optional<NodeBox> box = FindNodeBox(*node);
            ASSERT_TRUE(box);
            EXPECT_FALSE(box->Unturn({0.0f, 1.0f})) << node->GetName().CStr();
        }
        TransformOf(*_parent).SetScale2D({1.0f, 1.0f});
        EXPECT_FALSE(ReadNodeBox(TransformOf(*_child), _child->FindRect()).flat);
        ExpectAt(*_child, {0.0f, 0.0f});
    }

    TEST_F(TransformHierarchyTest, ATurnOffTheScreenIsSeenAlongZ) {
        RectOf(*_parent).SetPivot({0.0f, 0.0f});
        TransformOf(*_child).SetPosition({10.0f, 2.0f, 10.0f});
        RectOf(*_child).SetSize({10.0f, 4.0f});

        // About the Y axis by a sixth of a turn: widths halve, and what is deep comes sideways
        TransformOf(*_parent).SetRotation(Quat::FromAxisAngle({0.0f, 1.0f, 0.0f}, std::numbers::pi_v<float> / 3.0f));

        const float deep = 10.0f * std::sqrt(3.0f) / 2.0f;
        ExpectBox(*_child, {5.0f + deep, 2.0f, 5.0f, 4.0f});
        const Vec3 corner = TransformOf(*_child).GetWorldMatrix().TransformPoint({});
        EXPECT_NEAR(corner.x, 5.0f + deep, kTolerance);
        EXPECT_NEAR(corner.y, 2.0f, kTolerance);
        EXPECT_NEAR(corner.z, 5.0f - deep, kTolerance);
        // Edge on, no width is left to see
        TransformOf(*_parent).SetRotation(Quat::FromAxisAngle({0.0f, 1.0f, 0.0f}, std::numbers::pi_v<float> / 2.0f));
        EXPECT_NEAR(ReadNodeBox(TransformOf(*_child), _child->FindRect()).rect.w, 0.0f, kTolerance);
        TransformOf(*_parent).SetRotationDegrees(0.0f);
        ExpectBox(*_child, {10.0f, 2.0f, 10.0f, 4.0f});
    }

    TEST_F(TransformHierarchyTest, TheMatrixAndThe2DMapAgreeForAScaledAndTurnedChain) {
        TransformOf(*_parent).SetPosition({30.0f, 40.0f, 5.0f});
        TransformOf(*_parent).SetRotationDegrees(30.0f);
        TransformOf(*_parent).SetScale({2.0f, 0.5f, 3.0f});
        TransformOf(*_child).SetPosition({7.0f, -3.0f, 2.0f});
        TransformOf(*_child).SetRotationDegrees(-70.0f);

        const Mat4 matrix = TransformOf(*_child).GetWorldMatrix();
        const Affine2D map = TransformOf(*_child).GetWorld2D();

        for (const Vec2 point : {Vec2{}, Vec2{4.0f, 0.0f}, Vec2{1.0f, 3.0f}}) {
            const Vec3 deep = matrix.TransformPoint({point.x, point.y, 0.0f});
            EXPECT_NEAR(deep.x, map.TransformPoint(point).x, kTolerance);
            EXPECT_NEAR(deep.y, map.TransformPoint(point).y, kTolerance);
        }
        // The depth: the parent's, and the child's stretched by it
        EXPECT_NEAR(matrix.TransformPoint({}).z, 5.0f + 3.0f * 2.0f, kTolerance);
    }

    TEST_F(TransformHierarchyTest, TheDegreesReadBackAsTheyWereSetThroughAComponentThatIsAdded) {
        const auto transform = New<TransformComponent>();
        transform->SetRotationDegrees(370.0f);

        _group->AddComponent(transform);

        EXPECT_EQ(transform->GetRotationDegrees(), 370.0f);
        EXPECT_EQ(transform->GetWorldPlacement().rotationDegrees, 370.0f);
        transform->SetRotationDegrees(0.0f);
        EXPECT_EQ(transform->GetRotation(), Quat{});
    }

    TEST_F(TransformHierarchyTest, ARotationWrittenAnotherWayReadsAsTheHeadingOfItsXAxis) {
        TransformComponent& transform = TransformOf(*_parent);

        // Not of unit length, as a file may have it
        transform.SetRotation({0.0f, 0.0f, 3.0f, 3.0f});
        EXPECT_EQ(transform.GetRotationDegrees(), kQuarterTurn);
        ExpectAt(*_child, {56.0f, -20.0f}, kQuarterTurn);
        transform.SetRotation({0.0f, 0.0f, 0.0f, -1.0f});
        EXPECT_EQ(transform.GetRotationDegrees(), 0.0f);
        transform.SetRotation({0.0f, 0.0f, -1.0f, 0.0f});
        EXPECT_EQ(transform.GetRotationDegrees(), 180.0f);
        transform.SetRotation(Quat::FromAxisAngle({1.0f, 0.0f, 0.0f}, 1.0f));
        EXPECT_NEAR(transform.GetRotationDegrees(), 0.0f, kTolerance);
        // The degrees it reads are written over the whole rotation
        transform.SetRotationDegrees(transform.GetRotationDegrees());
        EXPECT_EQ(transform.GetRotation(), Quat{});
    }

    TEST_F(TransformHierarchyTest, ATurnAndAScaleComeBackFromASave) {
        TransformOf(*_parent).SetRotationDegrees(-135.0f);
        TransformOf(*_parent).SetScale({2.0f, -1.0f, 4.0f});
        TransformOf(*_parent).SetPosition({1.0f, 2.0f, 3.0f});
        pugi::xml_document document;
        AppendNodeElement(document, *_parent, NodeWriteOptions{.skipDefaults = true});

        const IntrusivePtr<SceneNode> loaded = DeserializeNode(document.first_child(), "TransformHierarchyTest");

        ASSERT_TRUE(loaded);
        const TransformComponent& transform = Require(loaded->FindTransform());
        EXPECT_NEAR(transform.GetRotationDegrees(), -135.0f, kTolerance);
        EXPECT_EQ(transform.GetScale(), (Vec3{2.0f, -1.0f, 4.0f}));
        EXPECT_EQ(transform.GetPosition(), (Vec3{1.0f, 2.0f, 3.0f}));
        // In no scene yet, the components know no node: the box is read with the rect at hand
        const NodeBoxValues alone = ReadNodeBox(transform, loaded->FindRect());
        const NodeBoxValues wanted = ReadNodeBox(TransformOf(*_parent), _parent->FindRect());
        EXPECT_NEAR(alone.rect.x, wanted.rect.x, kTolerance);
        EXPECT_NEAR(alone.rect.y, wanted.rect.y, kTolerance);
        EXPECT_NEAR(alone.rect.w, wanted.rect.w, kTolerance);
        EXPECT_EQ(alone.flipY, wanted.flipY);
    }

    TEST_F(TransformHierarchyTest, ASubtreeTakenOutIsPlacedOnItsOwnAndNeverTellsItsScene) {
        TransformOf(*_parent).SetPosition2D({100.0f, 100.0f});
        TransformOf(*_child).SetPosition2D({10.0f, 0.0f});
        ExpectAt(*_child, {110.0f, 100.0f});

        _parent->GetParent()->RemoveChild(_parent.Get());
        const uint64_t resolves = _scene->GetWorldResolves();

        ExpectAt(*_child, {110.0f, 100.0f});
        EXPECT_EQ(_scene->GetWorldResolves(), resolves);
        // The scene goes first: a read that wrote into it would show under a sanitizer
        _scene = nullptr;
        TransformOf(*_parent).SetPosition2D({200.0f, 100.0f});
        ExpectAt(*_child, {210.0f, 100.0f});
        // Left by its parents, the child stands alone
        _parent = nullptr;
        _group = nullptr;
        ExpectAt(*_child, {10.0f, 0.0f});
    }

    TEST_F(TransformHierarchyTest, ATurnedNodeWithANodeBelowComesAndGoesWithoutAnAllocation) {
        const auto comeAndGo = [this] {
            const IntrusivePtr<SceneNode> turned = AddBoxed(*_scene, nullptr, "Turned", {0.0f, 0.0f, 10.0f, 10.0f});
            TransformOf(*turned).SetRotationDegrees(30.0f);
            const IntrusivePtr<SceneNode> below = AddBoxed(*_scene, turned.Get(), "Below", {0.0f, 0.0f, 4.0f, 4.0f});
            static_cast<void>(TransformOf(*below).GetWorldPlacement());
            _scene->GetRootNode().RemoveChild(turned.Get());
        };
        // The pools and the lists take their room
        comeAndGo();
        comeAndGo();
        ExpectNoAllocations(comeAndGo);
    }

    TEST_F(TransformHierarchyDrawTest, ASteadyFrameRecomputesNothing) {
        const uint64_t resolves = _scene->GetWorldResolves();

        TransformOf(*_parent).SetPosition2D(TransformOf(*_parent).GetPosition2D());
        TransformOf(*_parent).SetScale2D(TransformOf(*_parent).GetScale2D());
        TransformOf(*_parent).SetRotation(TransformOf(*_parent).GetRotation());
        TransformOf(*_parent).SetRotationDegrees(TransformOf(*_parent).GetRotationDegrees());
        RectOf(*_parent).SetSize(RectOf(*_parent).GetSize());
        RectOf(*_parent).SetPivot(RectOf(*_parent).GetPivot());
        Frame();

        EXPECT_EQ(_scene->GetWorldResolves(), resolves);
    }

    TEST_F(TransformHierarchyDrawTest, AMovedNodeAndThoseBelowItAreRecomputedOnce) {
        const uint64_t resolves = _scene->GetWorldResolves();

        TransformOf(*_parent).SetPosition2D({120.0f, 100.0f});
        Frame();
        Frame();

        // The child, not the sibling; the place of the parent, which has nothing above it, is its own numbers
        EXPECT_EQ(_scene->GetWorldResolves(), resolves + 1);
    }

    TEST_F(TransformHierarchyDrawTest, AFlatNodeThatMovesAndTurnsIsNotRecomputed) {
        TransformOf(*_parent).SetRotationDegrees(0.0f);
        Frame();
        const uint64_t resolves = _scene->GetWorldResolves();

        TransformOf(*_child).SetPosition2D({20.0f, 5.0f});
        TransformOf(*_child).SetRotationDegrees(370.0f);
        Frame();

        ExpectAt(*_child, {120.0f, 105.0f}, 370.0f);
        EXPECT_EQ(_scene->GetWorldResolves(), resolves);
        // Under a turned parent it is flat no more, and back
        TransformOf(*_parent).SetRotationDegrees(90.0f);
        EXPECT_EQ(TransformOf(*_child).GetWorldPlacement().rotationDegrees, 460.0f);
        TransformOf(*_parent).SetRotationDegrees(0.0f);
        ExpectAt(*_child, {120.0f, 105.0f}, 370.0f);
        // A child moved while its parent waits to be resolved
        TransformOf(*_parent).SetPosition2D({200.0f, 100.0f});
        TransformOf(*_child).SetPosition2D({1.0f, 2.0f});
        ExpectAt(*_child, {201.0f, 102.0f}, 370.0f);
    }

    TEST_F(TransformHierarchyDrawTest, TheBoxOfACleanNodeFollowsItsRect) {
        TransformOf(*_child).SetPosition2D({10.0f, 0.0f});
        Frame();

        RectOf(*_child).SetSize({33.0f, 44.0f});
        RectOf(*_child).SetPivot({0.25f, 0.75f});

        const NodeBoxValues box = ReadNodeBox(TransformOf(*_child), _child->FindRect());
        EXPECT_EQ(box.size, (Vec2{33.0f, 44.0f}));
        EXPECT_EQ(box.pivot, (Vec2{0.25f, 0.75f}));
    }

    TEST_F(TransformHierarchyDrawTest, AFrameThatRecomputesAScaledOrADeepChainAllocatesNothing) {
        TransformOf(*_parent).SetScale2D({2.0f, 1.0f});
        Frame();
        ExpectNoAllocations([this] {
            TransformOf(*_parent).SetPosition2D({120.0f, 100.0f});
            Frame();
        });
        TransformOf(*_parent).SetRotation(Quat::FromAxisAngle({1.0f, 0.0f, 0.0f}, 0.5f));
        // The first frame makes the room for the matrices
        Frame();
        ExpectNoAllocations([this] {
            TransformOf(*_parent).SetPosition2D({130.0f, 100.0f});
            Frame();
        });
    }

    TEST_F(TransformHierarchyDrawTest, AFrameThatRecomputesAllocatesNothing) {
        ExpectNoAllocations([this] {
            TransformOf(*_parent).SetPosition2D({120.0f, 100.0f});
            Frame();
        });
    }

}  // namespace BECore::Tests
