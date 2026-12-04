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

}  // namespace BECore
