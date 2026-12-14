#include "SpriteMaterial.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <Generated/SpriteMaterial.gen.hpp>

namespace BECore {

    void SpriteMaterial::Load() {
        if (materialPath == _loadedPath) {
            return;
        }
        _loadedPath = materialPath;
        _resource = {};
        if (!materialPath.Empty()) {
            _resource = CoreManager::GetResourceManager().Load<MaterialResource>(materialPath.ToStringView());
        }
    }

}  // namespace BECore
