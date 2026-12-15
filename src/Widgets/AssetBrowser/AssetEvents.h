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
     * @brief The Asset Browser's selected asset is now @c path (virtual); empty when nothing is selected
     *
     * Emitted, not enqueued, from the model's `EndUpdate` and only when the selection differs from the last one told, so a rename that
     * moves it or a delete that clears it is one event and a steady frame sends none. The Todo tab reads it for its context.
     */
    struct AssetSelectedEvent : public EventBase<AssetSelectedEvent> {
        PoolString path;

        AssetSelectedEvent() = default;
        explicit AssetSelectedEvent(PoolString assetPath) : path(assetPath) {}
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
