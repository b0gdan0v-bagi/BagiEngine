#pragma once

#include <BECore/PoolString/PoolString.h>

namespace BECore {

    /**
     * @brief Has whoever holds the asset of the virtual `assets/` path @p path take in what stands there now, after the editor wrote or removed it, with or
     * without a file watch
     *
     * A model and a picture change in place and the sprites of the picture are read again; the audio sources and the terrains of the loaded scenes that
     * name a sound or a height map load it again; anything else is evicted, for its next load. A new content that does not load is logged and the old
     * one stays. Main thread, not while a scene updates or draws.
     */
    void ReloadAsset(PoolString path);

}  // namespace BECore
