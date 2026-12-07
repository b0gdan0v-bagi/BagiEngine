#pragma once

#include <BECore/Board/BoardView.h>
#include <BECore/Board/BoardZones.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class Scene;
    class SceneNode;

    /**
     * @brief Brings the preview of every board of @p scene up to date while its scenes are @p editing; @p editing false ends every one
     *
     * The preview is what a board that holds no view of a game shows in the editor: in each zone as many items as its `previewCount` asks for, with its
     * `previewFace`, of its `previewPrefab` or the board's. They are generated nodes, so no Save writes one, no copy holds one and no undo records
     * one. Every call follows what changed since the last: a field, a zone, a node added or removed. An unchanged scene writes and allocates
     * nothing. A sleeping board shows none, and so does a board inside an item of a board.
     *
     * Not to be called while the scene updates or draws.
     */
    void SyncBoardPreviews(Scene& scene, bool editing);

    /// For a node of an item of a preview, its root included: the node of the zone the item stands in. Null for every other node
    [[nodiscard]] SceneNode* FindPreviewZoneNode(const SceneNode& node);

    /**
     * @brief Makes @p view the preview of a board with the zones @p zones, writing only what differs; true when something did
     *
     * A zone whose name an earlier one has gets no item: a view names a zone, so its items would stand in the first. A key says the zone and the
     * slot, so the items of a zone stay what they are while the count of another changes.
     */
    [[nodiscard]] bool WriteBoardPreview(Span<const BoardZone> zones, BoardView& view);

}  // namespace BECore
