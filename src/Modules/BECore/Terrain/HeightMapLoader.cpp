#include "HeightMapLoader.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ContentRead.h>
#include <BECore/Terrain/HeightMapResource.h>
#include <Generated/HeightMapLoader.gen.hpp>

namespace BECore {

    HeightMapLoader::HeightMapLoader() : BackgroundResourceLoader(BE_TASK_LABEL("Load height map")) {}

    bool HeightMapLoader::CanLoad(StringView extension) const {
        return extension == kHeightMapFileSuffix;
    }

    IntrusivePtr<IResource> HeightMapLoader::Load(PoolString path) {
        BE_PROFILE_SCOPE("HeightMapLoader::Load");
        auto bytes = ReadContentBytes(CoreManager::GetFileSystem(), path.ToStringView(), kMaxHeightMapBytes);
        if (!bytes) {
            if (bytes.error().failure == ContentReadFailure::NotAFile) {
                LOG_ERROR("HeightMapLoader: cannot open '{}'", path.ToStringView());
            } else {
                LOG_ERROR("HeightMapLoader: cannot read '{}': {}", path.ToStringView(), bytes.error().reason);
            }
            return HeightMapResource::CreateFailed(path);
        }
        return HeightMapResource::Create(path, std::move(*bytes));
    }

}  // namespace BECore
