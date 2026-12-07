#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// One item of a board as a game publishes it
    struct BoardViewItem {
        BE_CLASS(BoardViewItem)

        BE_REFLECT_FIELD uint32_t key = 0;           ///< names the item from one view to the next; chosen by the game, zero names none
        BE_REFLECT_FIELD PoolString zone;            ///< the name of the node of the zone
        BE_REFLECT_FIELD int32_t index = 0;          ///< of the slot in the zone, from 0
        BE_REFLECT_FIELD PoolString face;            ///< what the item shows (ItemFaceComponent); empty: nothing, as of a tile seen from its back
        BE_REFLECT_FIELD PoolString prefab;          ///< the node file of the item (`nodes/Tile`); empty: the board's
        BE_REFLECT_FIELD PoolString from;            ///< for a key that is new to the board: the zone it comes from, empty to appear on its slot
        BE_REFLECT_FIELD int32_t fromIndex = 0;      ///< of the slot in that zone
        BE_REFLECT_FIELD Vector<PoolString> states;  ///< the names of the view states it is in (ItemStatesComponent of its prefab)
    };

    /**
     * @brief The whole picture of a board: every item there is to be seen, and nothing else
     *
     * The engine knows no rules and hides nothing: the game decides here what a player may see, so an item of an opponent gets an empty face and a key
     * that says nothing about it.
     */
    struct BoardView {
        BE_CLASS(BoardView)

        BE_REFLECT_FIELD Vector<BoardViewItem> items;
    };

}  // namespace BECore
