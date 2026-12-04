#pragma once

#include <BECore/PoolString/PoolString.h>
#include <Events/EventBase.h>

namespace BECore {

    /**
     * @brief A request to open the window of the asset @c path (virtual): the Asset Browser's double click on a tile
     *
     * Emitted, not enqueued. `AssetInspectorWidget` answers it; in an editor without that widget nothing happens.
     */
    struct AssetOpenRequestEvent : public EventBase<AssetOpenRequestEvent> {
        PoolString path;

        AssetOpenRequestEvent() = default;
        explicit AssetOpenRequestEvent(PoolString assetPath) : path(assetPath) {}
    };

    /**
     * @brief The Asset Browser renamed the file @c oldPath to @c newPath (both virtual), or deleted it: @c newPath is empty then
     *
     * Emitted once the disk changed, not enqueued. A delete or rename made elsewhere sends nothing: only the file watch sees it.
     */
    struct AssetMovedEvent : public EventBase<AssetMovedEvent> {
        PoolString oldPath;
        PoolString newPath;

        AssetMovedEvent() = default;
        AssetMovedEvent(PoolString from, PoolString to) : oldPath(from), newPath(to) {}
    };

}  // namespace BECore
