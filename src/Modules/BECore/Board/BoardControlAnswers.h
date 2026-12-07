#pragma once

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// A point of the scene
    struct BoardPointAnswer {
        BE_CLASS(BoardPointAnswer)

        BE_REFLECT_FIELD float x = 0.0f;
        BE_REFLECT_FIELD float y = 0.0f;
    };

    /// A size in scene units
    struct BoardSizeAnswer {
        BE_CLASS(BoardSizeAnswer)

        BE_REFLECT_FIELD float height = 0.0f;
        BE_REFLECT_FIELD float width = 0.0f;
    };

    /// An upright rect of the scene, its place the top left corner
    struct BoardRectAnswer {
        BE_CLASS(BoardRectAnswer)

        BE_REFLECT_FIELD float height = 0.0f;
        BE_REFLECT_FIELD float width = 0.0f;
        BE_REFLECT_FIELD float x = 0.0f;
        BE_REFLECT_FIELD float y = 0.0f;
    };

    /// An item in the `items` of a board of `board_state`
    struct BoardItemAnswer {
        BE_CLASS(BoardItemAnswer)

        /// The middle of the box of its root as it stands now: where a client clicks it
        BE_REFLECT_FIELD BoardPointAnswer centre;
        /// Empty for an item that shows none
        BE_REFLECT_FIELD PoolString face;
        BE_REFLECT_FIELD bool grabbed = false;
        BE_REFLECT_FIELD int32_t index = 0;
        BE_REFLECT_FIELD uint32_t key = 0;
        BE_REFLECT_FIELD ArenaVector<PoolString> marks;
        BE_REFLECT_FIELD bool moving = false;
        /// Of the upright rect around that box
        BE_REFLECT_FIELD BoardSizeAnswer size;
        /// The view states of its view
        BE_REFLECT_FIELD ArenaVector<PoolString> states;
        /// False where its face, its states, a sleeping board or a hidden node above takes it out of the picture
        BE_REFLECT_FIELD bool visible = false;
        BE_REFLECT_FIELD PoolString zone;
    };

    /// A zone in the `zones` of a board of `board_state`, in tree order
    struct BoardZoneAnswer {
        BE_CLASS(BoardZoneAnswer)

        /// The upright rect around the area; left out for a zone whose node gives no box of some size
        BE_REFLECT_FIELD Optional<BoardRectAnswer> bounds;
        /// The items shown in it
        BE_REFLECT_FIELD int32_t items = 0;
        BE_REFLECT_FIELD PoolString name;
        /// The path of the node in its scene (`SceneNodePath.h`)
        BE_REFLECT_FIELD String node;
    };

    /// An `ItemBoardComponent` of the active scene
    struct BoardAnswer {
        BE_CLASS(BoardAnswer)

        BE_REFLECT_FIELD bool enabled = false;
        /// By ascending key
        BE_REFLECT_FIELD ArenaVector<BoardItemAnswer> items;
        BE_REFLECT_FIELD bool moving = false;
        /// The path of the node in its scene (`SceneNodePath.h`)
        BE_REFLECT_FIELD String node;
        BE_REFLECT_FIELD ArenaVector<BoardZoneAnswer> zones;
    };

    /// The answer of `board_state`
    struct BoardStateAnswer {
        BE_CLASS(BoardStateAnswer)

        BE_REFLECT_FIELD ArenaVector<BoardAnswer> boards;
    };

}  // namespace BECore
