#pragma once

#include <BECore/Board/ItemPlacement.h>
#include <BECore/Board/ItemZoneComponent.h>
#include <BECore/Math/Affine2D.h>
#include <BECore/Math/Quat.h>
#include <BECore/Math/Vec2.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class SceneNode;

    /**
     * @brief A zone as its board found it: all that the places of its items are made from, besides the items
     *
     * The board's box space is the space the children of the board node are placed in. The frame is composed from the transforms of the nodes between the
     * board node and the zone, the zone's included and the board's not, so a board that moves changes nothing here. As 2D sees it: a turn of those nodes
     * off the Z axis counts by its heading, and a shear of an uneven scale above a turn is dropped.
     */
    struct BoardZone {
        IntrusivePtr<ItemZoneComponent> layout;
        PoolString name;  ///< of the node
        uint32_t layoutVersion = 0;
        Vec2 area;                ///< the size of the RectComponent of the node, zero without one
        Affine2D toBoard;         ///< from the box space of the zone's node into the board's
        float z = 0.0f;           ///< of the zone's plane in the board's space
        float depthScale = 1.0f;  ///< of a height above that plane

        /// True when @p other gives every item the place this one gives it
        [[nodiscard]] bool IsSameAs(const BoardZone& other) const;
    };

    /**
     * @brief Fills @p zones with the zones below @p boardNode, in tree order
     *
     * Passed over with all below them: the children of the board node whose runtime id is in @p itemNodes, and a node with a board of its own, whose
     * zones are that board's.
     */
    void CollectBoardZones(const SceneNode& boardNode, const FlatSet<uint64_t>& itemNodes, Vector<BoardZone>& zones);

    /// The turn of @p rotation as 2D sees it, the heading of the turned X axis, in radians clockwise on the screen
    [[nodiscard]] float HeadingOf(const Quat& rotation);

    /// @p slot, an answer of the layout of @p zone, in the board's box space, with @p order as its place in the zone's draw order
    [[nodiscard]] ItemPlacement PlaceInBoard(const BoardZone& zone, const ItemPlacement& slot, int32_t order);

    /**
     * @brief Writes the transform of @p root, the root node of an item, so that the centre of its box stands at the position of @p placement, turned and
     * scaled as it says, whatever the pivot of the box. A node without a TransformComponent is left alone
     */
    void WriteItemRoot(SceneNode& root, const ItemPlacement& placement);

}  // namespace BECore
