#include "NodeBoxTest.h"

#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Generated/NodeBoxTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    void RectSeenOnAttachComponent::OnAttached() {
        seen = GetNode().FindRect();
    }

    namespace {

        constexpr float kTolerance = 1e-3f;
        constexpr float kQuarterTurn = 90.0f;

        void ExpectNear(Vec2 actual, Vec2 expected) {
            EXPECT_NEAR(actual.x, expected.x, kTolerance);
            EXPECT_NEAR(actual.y, expected.y, kTolerance);
        }

        void ExpectCorners(const NodeBox& box, const NodeBox::Corners& expected) {
            const NodeBox::Corners corners = box.GetCorners();
            for (size_t index = 0; index < corners.size(); ++index) {
                SCOPED_TRACE(index);
                ExpectNear(corners[index], expected[index]);
            }
        }

        /// FindTransform() and FindRect() against the list of the node
        void ExpectGeometryOfTheList(const SceneNode& node) {
            EXPECT_EQ(node.FindTransform(), node.GetComponent<TransformComponent>().Get());
            EXPECT_EQ(node.FindRect(), node.GetComponent<RectComponent>().Get());
        }

        /// A scene with no nodes, ready for edits
        IntrusivePtr<Scene> MakeScene() {
            EngineEnvironment::EnsureCoreServices();
            auto scene = New<Scene>();
            scene->Initialize();
            return scene;
        }

        /// A node of @p components, read as a load reads it: in no scene yet
        IntrusivePtr<SceneNode> LoadNode(const char* components) {
            EngineEnvironment::EnsureCoreServices();
            pugi::xml_document document;
            document.load_string(Format(R"(<node name="Loaded"><components>{}</components></node>)", components).c_str());
            return DeserializeNode(document.document_element(), "NodeBoxTest");
        }

    }  // namespace

    TEST(NodeBoxTest, ANodeInASceneFollowsEveryChangeOfItsTransformAndRect) {
        const IntrusivePtr<Scene> scene = MakeScene();
        const auto node = scene->CreateNode("Boxed"_intern, nullptr);
        EXPECT_EQ(node->FindTransform(), nullptr);
        EXPECT_EQ(node->FindRect(), nullptr);

        const auto rect = New<RectComponent>();
        const auto transform = New<TransformComponent>();
        node->AddComponent(rect);
        node->AddComponent(transform);
        EXPECT_EQ(node->FindRect(), rect.Get());
        EXPECT_EQ(node->FindTransform(), transform.Get());

        const auto replacement = New<RectComponent>();
        node->AddComponent(replacement);
        EXPECT_EQ(node->FindRect(), replacement.Get());

        node->RemoveComponent("RectComponent"_intern);
        EXPECT_EQ(node->FindRect(), nullptr);
        EXPECT_EQ(node->FindTransform(), transform.Get());

        ASSERT_TRUE(node->InsertComponent(rect, 0));
        EXPECT_EQ(node->FindRect(), rect.Get());
        node->RemoveComponent("TransformComponent"_intern);
        EXPECT_EQ(node->FindTransform(), nullptr);
        EXPECT_EQ(node->FindRect(), rect.Get());
    }

    TEST(NodeBoxTest, ALoadedNodeAnswersForItsTransformAndRectBeforeAndAfterItEntersAScene) {
        const IntrusivePtr<Scene> scene = MakeScene();
        const auto node = LoadNode(R"(<component type="TransformComponent"/><component type="RectComponent" width="4" height="5"/>)");
        ASSERT_NE(node->FindTransform(), nullptr);
        ASSERT_NE(node->FindRect(), nullptr);
        EXPECT_EQ(node->FindRect()->GetSize(), (Vec2{4.0f, 5.0f}));
        ExpectGeometryOfTheList(*node);

        ASSERT_TRUE(scene->InsertNode(node));
        ASSERT_NE(node->FindRect(), nullptr);
        ExpectGeometryOfTheList(*node);

        const IntrusivePtr<SceneNode> copy = scene->DuplicateNode(*node);
        ASSERT_TRUE(copy);
        ASSERT_NE(copy->FindTransform(), nullptr);
        ASSERT_NE(copy->FindRect(), nullptr);
        EXPECT_NE(copy->FindRect(), node->FindRect());
        ExpectGeometryOfTheList(*copy);
    }

    TEST(NodeBoxTest, AComponentAttachedByALoadFindsARectListedAfterIt) {
        const IntrusivePtr<Scene> scene = MakeScene();
        const auto node = LoadNode(R"(<component type="RectSeenOnAttachComponent"/><component type="RectComponent"/>)");
        const auto probe = node->GetComponent<RectSeenOnAttachComponent>();
        ASSERT_TRUE(probe);

        ASSERT_TRUE(scene->InsertNode(node));

        ASSERT_NE(node->FindRect(), nullptr);
        EXPECT_EQ(probe->seen, node->FindRect());
    }

    TEST(NodeBoxTest, TheUprightRectOfATurnedNodeIsItsFieldsExactly) {
        const auto node = New<SceneNode>();
        const auto transform = AddNodeBox(*node, {0.1f, 1000.7f, 33.3f, 0.7f});
        transform->SetRotationDegrees(33.0f);
        ASSERT_TRUE(SetNodePivot(*node, {0.3f, 0.9f}));

        const Optional<NodeBox> box = FindNodeBox(*node);

        ASSERT_TRUE(box.has_value());
        EXPECT_FALSE(box->IsUpright());
        EXPECT_EQ(box->GetUprightRect().x, 0.1f);
        EXPECT_EQ(box->GetUprightRect().y, 1000.7f);
        EXPECT_EQ(box->GetUprightRect().w, 33.3f);
        EXPECT_EQ(box->GetUprightRect().h, 0.7f);
        EXPECT_EQ(box->GetSize(), (Vec2{33.3f, 0.7f}));
    }

    TEST(NodeBoxTest, AQuarterTurnAboutTheCentreSwapsTheSides) {
        const NodeBox box({0.0f, 0.0f, 200.0f, 20.0f}, kQuarterTurn, {0.5f, 0.5f});

        ExpectCorners(box, {Vec2{110.0f, -90.0f}, Vec2{110.0f, 110.0f}, Vec2{90.0f, 110.0f}, Vec2{90.0f, -90.0f}});
        const Rect bounds = box.GetBounds();
        ExpectNear({bounds.x, bounds.y}, {90.0f, -90.0f});
        ExpectNear({bounds.w, bounds.h}, {20.0f, 200.0f});
    }

    TEST(NodeBoxTest, AQuarterTurnAboutACornerKeepsThatCorner) {
        const NodeBox box({10.0f, 20.0f, 40.0f, 10.0f}, kQuarterTurn, {0.0f, 0.0f});

        ExpectCorners(box, {Vec2{10.0f, 20.0f}, Vec2{10.0f, 60.0f}, Vec2{0.0f, 60.0f}, Vec2{0.0f, 20.0f}});
    }

    TEST(NodeBoxTest, ASceneAndABoxPointMapIntoEachOther) {
        const NodeBox box({10.0f, 20.0f, 40.0f, 10.0f}, kQuarterTurn, {0.0f, 0.0f});
        const Vec2 inBox{30.0f, 4.0f};

        const Vec2 inScene = box.GetBoxToScene().TransformPoint(inBox);

        ExpectNear(inScene, {6.0f, 50.0f});
        ExpectNear(Require(box.GetSceneToBox()).TransformPoint(inScene), inBox);
    }

    TEST(NodeBoxTest, AnUnturnedTestSpaceIsTheSceneForAnUprightBoxAndTheBoxForATurnedOne) {
        const Rect rect{10.0f, 20.0f, 40.0f, 10.0f};
        const Vec2 point{0.1f, 50.3f};

        const NodeBox::Unturned upright = Require(NodeBox(rect, 0.0f, {0.5f, 0.5f}).Unturn(point));
        EXPECT_EQ(upright.point, point);
        EXPECT_EQ(upright.rect.x, rect.x);

        const NodeBox::Unturned turned = Require(NodeBox(rect, kQuarterTurn, {0.0f, 0.0f}).Unturn({6.0f, 50.0f}));
        ExpectNear(turned.point, {30.0f, 4.0f});
        EXPECT_EQ(turned.rect.x, 0.0f);
        EXPECT_EQ(turned.rect.w, rect.w);
    }

    TEST(NodeBoxTest, ANodeWithoutATransformHasNoBoxAndTakesNoWrite) {
        const auto node = New<SceneNode>();

        EXPECT_FALSE(FindNodeBox(*node).has_value());
        EXPECT_FALSE(GetNodeSize(*node).has_value());
        EXPECT_FALSE(GetNodePivot(*node).has_value());
        EXPECT_FALSE(SetNodeSize(*node, {1.0f, 1.0f}));
        EXPECT_FALSE(SetNodePivot(*node, {0.0f, 0.0f}));
        EXPECT_TRUE(node->GetComponents().empty());
    }

    TEST(NodeBoxTest, AWrittenBoxIsReadBack) {
        const auto node = New<SceneNode>();

        const auto transform = AddNodeBox(*node, {1.0f, 2.0f, 3.0f, 4.0f});

        EXPECT_EQ(transform->GetPosition2D(), (Vec2{1.0f, 2.0f}));
        EXPECT_EQ(Require(GetNodeSize(*node)), (Vec2{3.0f, 4.0f}));
        ASSERT_TRUE(SetNodeSize(*node, {5.0f, 6.0f}));
        ASSERT_TRUE(SetNodePivot(*node, {0.25f, 1.0f}));
        EXPECT_EQ(Require(GetNodeSize(*node)), (Vec2{5.0f, 6.0f}));
        EXPECT_EQ(Require(GetNodePivot(*node)), (Vec2{0.25f, 1.0f}));
    }

    TEST(NodeBoxTest, AddingABoxToANodeWithATransformKeepsItAndItsTurn) {
        const auto node = New<SceneNode>();
        const auto first = AddNodeBox(*node, {1.0f, 2.0f, 3.0f, 4.0f});
        first->SetRotationDegrees(kQuarterTurn);
        ASSERT_TRUE(SetNodePivot(*node, {0.0f, 1.0f}));

        const auto second = AddNodeBox(*node, {7.0f, 8.0f, 9.0f, 10.0f});

        EXPECT_EQ(second.Get(), first.Get());
        EXPECT_EQ(node->GetComponents().size(), 2u);
        EXPECT_EQ(first->GetRotationDegrees(), kQuarterTurn);
        EXPECT_EQ(Require(GetNodePivot(*node)), (Vec2{0.0f, 1.0f}));
        EXPECT_EQ(first->GetPosition2D(), (Vec2{7.0f, 8.0f}));
        EXPECT_EQ(Require(GetNodeSize(*node)), (Vec2{9.0f, 10.0f}));
    }

    TEST(NodeBoxTest, ARectAddedBesideATransformTakesItsPivot) {
        const auto node = LoadNode(R"(<component type="TransformComponent" rotation="90" pivotX="0" pivotY="1"/>)");

        AddNodeBox(*node, {1.0f, 2.0f, 3.0f, 4.0f});

        const RectComponent& rect = Require(node->FindRect());
        EXPECT_EQ(rect.GetPivot(), (Vec2{0.0f, 1.0f}));
        EXPECT_EQ(rect.GetSize(), (Vec2{3.0f, 4.0f}));
        EXPECT_EQ(Require(node->FindTransform()).GetRotationDegrees(), kQuarterTurn);
    }

    TEST(NodeBoxTest, TheRectGivesTheSizeAndThePivotWhateverTheTransformHolds) {
        const auto node = LoadNode(R"(<component type="TransformComponent" x="1" y="2" width="30" height="40" pivotX="0.1" pivotY="0.2"/>)"
                                   R"(<component type="RectComponent" width="5" height="6" pivotX="0.3" pivotY="0.4"/>)");

        EXPECT_EQ(Require(GetNodeSize(*node)), (Vec2{5.0f, 6.0f}));
        EXPECT_EQ(Require(GetNodePivot(*node)), (Vec2{0.3f, 0.4f}));
        const Optional<NodeBox> box = FindNodeBox(*node);
        ASSERT_TRUE(box.has_value());
        EXPECT_EQ(box->GetSize(), (Vec2{5.0f, 6.0f}));

        ASSERT_TRUE(SetNodeSize(*node, {7.0f, 8.0f}));
        ASSERT_TRUE(SetNodePivot(*node, {0.6f, 0.7f}));

        const RectComponent& rect = Require(node->FindRect());
        EXPECT_EQ(rect.GetSize(), (Vec2{7.0f, 8.0f}));
        EXPECT_EQ(rect.GetPivot(), (Vec2{0.6f, 0.7f}));
        const TransformComponent& transform = Require(node->FindTransform());
        EXPECT_EQ(transform._width, 30.0f);
        EXPECT_EQ(transform._pivotY, 0.2f);
    }

    TEST(NodeBoxTest, ANodeWithoutARectKeepsItsSizeAndPivotInItsTransform) {
        const auto node = LoadNode(R"(<component type="TransformComponent" width="30" height="40" pivotX="0.1" pivotY="0.2"/>)");

        EXPECT_EQ(Require(GetNodeSize(*node)), (Vec2{30.0f, 40.0f}));
        EXPECT_EQ(Require(GetNodePivot(*node)), (Vec2{0.1f, 0.2f}));

        ASSERT_TRUE(SetNodeSize(*node, {7.0f, 8.0f}));
        ASSERT_TRUE(SetNodePivot(*node, {0.6f, 0.7f}));

        EXPECT_EQ(node->GetComponents().size(), 1u);
        const TransformComponent& transform = Require(node->FindTransform());
        EXPECT_EQ(transform._width, 7.0f);
        EXPECT_EQ(transform._height, 8.0f);
        EXPECT_EQ(transform._pivotX, 0.6f);
        EXPECT_EQ(transform._pivotY, 0.7f);
    }

    TEST(NodeBoxTest, ARectWithoutATransformPlacesNothing) {
        const auto node = LoadNode(R"(<component type="RectComponent" width="5" height="6"/>)");

        EXPECT_FALSE(FindNodeBox(*node).has_value());
        EXPECT_FALSE(GetNodeSize(*node).has_value());
        EXPECT_FALSE(SetNodeSize(*node, {1.0f, 1.0f}));
        EXPECT_EQ(Require(node->FindRect()).GetSize(), (Vec2{5.0f, 6.0f}));
    }

}  // namespace BECore::Tests
