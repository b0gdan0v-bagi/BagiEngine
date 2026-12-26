#pragma once

#include <BECore/PoolString/PoolString.h>

/**
 * The reload of the drawn and collided ground after a write of a `.r16`, apart from the writers so that those take every service as a parameter
 */

namespace BECore {

    /// Has the tiles of the loaded scenes that name the height map @p path read it again; nothing without a scene manager
    void ReloadLoadedTerrains(PoolString path);

}  // namespace BECore
