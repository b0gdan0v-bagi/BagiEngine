#pragma once

#include <BECore/Board/BoardView.h>
#include <BECore/Board/ItemBoardComponent.h>
#include <BECore/Board/ItemZoneComponent.h>
#include <BECore/Math/Quat.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <cstdint>
#include <numbers>

namespace BECore::Tests {

    /*
     * The page "a board" of the guide for people (`docs/guide/board.md`) excerpts the class below: a layout of a game's own. It is here and not in the
     * page so that it is compiled and run by `GuideBoardExampleTest`. The class name is used by this example only, because the reflection registry
     * refuses two classes of one name.
     */
    namespace GuideBoardExample {

        /**
         * @brief The tiles of a claimed set side by side from the left, standing on one line, one of them lying sideways; those after it make room
         *
         * Which one lies sideways is run-time state that no file holds: the game writes it before it shows the view that goes with it.
         */
        class ClaimRowZoneComponent : public ItemZoneComponent {
            BE_CLASS(ClaimRowZoneComponent)
        public:
            static constexpr int32_t kNoneSideways = -1;

            [[nodiscard]] ItemPlacement PlaceSlot(const ItemSlotQuery& query) const override {
                const ItemSlotQuery slotQuery = Sanitized(query);
                const Vec2 slot = ResolveSlotSize(slotQuery.itemSize);
                const bool sideways = slotQuery.index == _sideways;
                const bool pushed = _sideways != kNoneSideways && slotQuery.index > _sideways;
                // A tile on its side takes its height of the row's length, and sits lower to stand on the same line
                const float extra = slot.y - slot.x;
                const float left = static_cast<float>(slotQuery.index) * (slot.x + GetGap().x) + (pushed ? extra : 0.0f);
                const float width = sideways ? slot.y : slot.x;
                const float drop = sideways ? extra * 0.5f : 0.0f;
                ItemPlacement placement = MakePlacement(slotQuery, {left + width * 0.5f, slotQuery.area.y * 0.5f + drop, 0.0f});
                if (sideways) {
                    placement.rotation = Quat::FromAxisAngle({0.0f, 0.0f, 1.0f}, kQuarterTurn);
                }
                return placement;
            }

            /// Lays the tile of slot @p index on its side, none for kNoneSideways
            void SetSideways(int32_t index) {
                const int32_t sideways = index < 0 ? kNoneSideways : index;
                if (sideways != _sideways) {
                    _sideways = sideways;
                    Invalidate();  // the board asks for the places again
                }
            }

        private:
            static constexpr float kQuarterTurn = std::numbers::pi_v<float> / 2.0f;

            int32_t _sideways = kNoneSideways;
        };

        /// What a game does when a tile is claimed into @p meld: the state of its layout first, then the view that goes with it
        inline void ShowClaim(ItemBoardComponent& board, ClaimRowZoneComponent& meld, const BoardView& view, int32_t claimedSlot) {
            meld.SetSideways(claimedSlot);
            board.Show(view);
        }

    }  // namespace GuideBoardExample

}  // namespace BECore::Tests
