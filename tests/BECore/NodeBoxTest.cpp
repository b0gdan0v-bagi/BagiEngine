#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/SceneNode.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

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

    }  // namespace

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
        EXPECT_EQ(node->GetComponents().size(), 1u);
        EXPECT_EQ(first->GetRotationDegrees(), kQuarterTurn);
        EXPECT_EQ(Require(GetNodePivot(*node)), (Vec2{0.0f, 1.0f}));
        EXPECT_EQ(first->GetPosition2D(), (Vec2{7.0f, 8.0f}));
        EXPECT_EQ(Require(GetNodeSize(*node)), (Vec2{9.0f, 10.0f}));
    }

}  // namespace BECore::Tests
