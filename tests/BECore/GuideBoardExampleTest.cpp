#include <BECore/Board/ItemBoardComponent.h>
#include <BECore/GuideBoardExampleZone.h>
#include <BECore/ItemBoardTestSupport.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <Generated/GuideBoardExampleZone.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// A tile is 10 x 20: upright in slot i of Meld its centre is at (105 + 10 i, 50)
        constexpr StringView kClaimBoardNodes = R"(<node name="Board"><components><component type="ItemBoardComponent" prefab="Tile"><moves>
  <move to="Meld" duration="0.5" ease="Linear"/>
</moves></component></components><children>
  <node name="Meld"><components><component type="TransformComponent" x="100" y="50"/><component type="ClaimRowZoneComponent"/></components></node>
  <node name="Discard"><components><component type="TransformComponent" x="100" y="200"/><component type="RowZoneComponent"/></components></node>
</children></node>)";

    }  // namespace

    class GuideBoardExampleTest : public ItemBoardTestBase {
    protected:
        void TearDown() override {
            ItemBoardTestBase::TearDown();
            CoreManager::GetTime().Reset();
            CoreManager::GetFrameDemand().Reset();
        }

        StringView GetBoardNodes() const override {
            return kClaimBoardNodes;
        }

        /// The key of the item under @p point of the scene, zero without one
        [[nodiscard]] uint32_t KeyAt(Vec2 point) {
            const Optional<BoardHit> hit = _board->HitTest(BoardRay::ThroughScenePoint(point), 0, [](const BoardHit& candidate) { return candidate.key != 0; });
            return hit ? hit->key : 0;
        }
    };

    TEST_F(GuideBoardExampleTest, TheNeighboursOfAClaimedTileMakeRoomAtOnceWhileItFliesInAndLiesSideways) {
        // Two tiles of a set with room for a third between them, and the tile another player discarded
        Show({MakeBoardItem(1, "Meld"_intern, 0), MakeBoardItem(2, "Meld"_intern, 2), MakeBoardItem(3, "Discard"_intern, 0)});
        ExpectCentre(2, 125.0f, 50.0f);

        const auto meld = Node("Meld").GetComponent<GuideBoardExample::ClaimRowZoneComponent>();
        ASSERT_NE(meld, nullptr);
        GuideBoardExample::ShowClaim(*_board, *meld, MakeBoardView({MakeBoardItem(1, "Meld"_intern, 0), MakeBoardItem(2, "Meld"_intern, 2), MakeBoardItem(3, "Meld"_intern, 1)}), 1);
        EXPECT_FALSE(_board->IsMoving(2)) << "what the layout moved is no move of the view";
        ExpectCentre(2, 135.0f, 50.0f);
        EXPECT_TRUE(_board->IsMoving(3));

        CoreManager::GetTime().Advance(0.25);
        Update();
        CoreManager::GetTime().Advance(0.25);
        Update();
        ASSERT_FALSE(_board->IsMoving());
        ExpectCentre(1, 105.0f, 50.0f);
        ExpectCentre(3, 120.0f, 55.0f);
        EXPECT_EQ(KeyAt({128.0f, 55.0f}), 3u) << "it is as long as an upright tile is high";
        EXPECT_EQ(KeyAt({120.0f, 43.0f}), 0u) << "and as low as an upright one is wide";
    }

}  // namespace BECore::Tests
