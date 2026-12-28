#pragma once

#include <BECore/Board/BoardHit.h>
#include <BECore/Board/BoardZones.h>
#include <BECore/Board/ItemPlacement.h>
#include <BECore/Math/Affine2D.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    class SceneNode;

    /// The most slots of one zone that are walked, for a pointer or an outline: the fields of a zone are a file's to write
    inline constexpr int32_t kMaxZoneSlots = 4096;

    /// A box standing in a board's box space, turned and scaled as a slot, an item or the area of a zone is
    struct BoardQuad {
        Vec2 size;            ///< unscaled
        Affine2D boxToBoard;  ///< takes the box {0, 0, size} onto where it stands
        float z = 0.0f;       ///< of its plane in the board's space

        /// Edges are inside; a box with no area holds nothing, and a point that is no number is in none
        [[nodiscard]] bool Contains(Vec2 boardPoint) const;
    };

    /// The box of an item of @p size that stands as @p placement, in the board's space, says (WriteItemRoot())
    [[nodiscard]] BoardQuad MakeBoardQuad(const ItemPlacement& placement, Vec2 size);

    /// The area of @p zone, the box of its node; empty where the node gives no box of some size
    [[nodiscard]] Optional<BoardQuad> FindZoneArea(const BoardZone& zone);

    /// The number of slots a zone has when @p index is the highest among its items
    [[nodiscard]] int32_t SlotsUpTo(int32_t index);

    /**
     * @brief The slot @p index of @p zone in the board's space, its place in the zone's draw order filled in
     *
     * @p itemCount is SlotsUpTo() of the highest index among the items of the zone, zero with none. The count the layout is asked with covers
     * @p index too, so a free slot above the items is where an item put there would stand.
     */
    [[nodiscard]] ItemPlacement PlaceSlotInBoard(const BoardZone& zone, int32_t itemCount, int32_t index, Vec2 itemSize);

    /// The slots of @p zone a pointer may hit, counted from 0: ItemZoneComponent::CountSlots() held within kMaxZoneSlots
    [[nodiscard]] int32_t CountZoneSlots(const BoardZone& zone, int32_t itemCount, Vec2 itemSize);

    /**
     * @brief The item size a slot of @p layout is asked about with: @p itemSize, of the item that gives the slot its box (zero: none does), its missing
     * sides taken from the slot size of the zone; empty where a side stays missing, so that no slot has a box
     */
    [[nodiscard]] Optional<Vec2> ResolveSlotItemSize(const ItemZoneComponent& layout, Vec2 itemSize);

    /// The box space of a board, in which the children of its node are placed, against the scene
    struct BoardSpace {
        Affine2D toScene;
        Affine2D toBoard;
        float z = 0.0f;  ///< of the board's zero plane in the scene
        float depthScale = 1.0f;

        /// Where @p ray meets the plane at the height @p boardZ, in the board's space; empty for a ray that runs along the plane or away from it
        [[nodiscard]] Optional<Vec2> Meet(const BoardRay& ray, float boardZ) const;

        /// True when @p ray meets the plane of @p quad inside it
        [[nodiscard]] bool IsUnder(const BoardRay& ray, const BoardQuad& quad) const;
    };

    /**
     * @brief The space of the board of @p boardNode: the box space of the node or of its nearest ancestor with a transform, the scene's without one;
     * empty where that box is flat in the scene
     */
    [[nodiscard]] Optional<BoardSpace> FindBoardSpace(const SceneNode& boardNode);

    /// What a quad of an outline stands for
    CORE_ENUM(BoardOutlineKind, uint8_t, Area, Slot, FirstSlot)

    /// One quad of what an editor draws over a zone, in scene space
    struct BoardOutlineQuad {
        Array<Vec2, 4> corners;  ///< round the box, from its top left corner as the box stands
        BoardOutlineKind kind = BoardOutlineKind::Area;
    };

    /**
     * @brief Appends to @p quads the outline of what @p node stands for: of a node with a board every zone of the board, of the node of a zone that zone;
     * nothing for any other node and for a board whose space is flat
     *
     * A zone gives its area, where its node has a box, and then its slots in their order, the first one marked: as many as its preview asks for, else
     * those of the empty zone (CountZoneSlots()). A slot has the box of its zone's slot size, else of an item that stands in the zone, a preview's
     * included; without either there is the area alone.
     *
     * @p zones is scratch, empty again at the return; nothing is allocated while it and @p quads stay within their capacities.
     */
    void AppendBoardOutlines(const SceneNode& node, Vector<BoardZone>& zones, Vector<BoardOutlineQuad>& quads);

    /// In the order they lie over each other, the topmost first
    CORE_ENUM(BoardHitTier, uint8_t, Item, Slot, Area)

    /// One answer there is under a ray, and what places it among the others (ItemBoardComponent::HitTest)
    struct BoardHitCandidate {
        BoardHit hit;
        BoardHitTier tier = BoardHitTier::Item;
        int32_t major = 0;  ///< of an item its layer, of a slot or an area the position of its zone in tree order
        int32_t minor = 0;  ///< of an item its draw key, of a slot its place in the draw order of the zone

        /// True when this one lies over @p other
        [[nodiscard]] bool IsAbove(const BoardHitCandidate& other) const;
    };

}  // namespace BECore
