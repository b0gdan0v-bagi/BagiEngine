#include "LoadedTerrains.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Terrain/TerrainComponent.h>

namespace BECore {

    void ReloadLoadedTerrains(PoolString path) {
        if (const SceneManager* const scenes = CoreManager::FindSceneManager()) {
            ReloadTerrainHeightMaps(scenes->GetScenes(), path);
        }
    }

}  // namespace BECore
