#include "HeightMapLoader.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Terrain/HeightMapResource.h>
#include <Generated/HeightMapLoader.gen.hpp>

namespace BECore {

    HeightMapLoader::HeightMapLoader() : BackgroundResourceLoader(BE_TASK_LABEL("Load height map")) {}

    bool HeightMapLoader::CanLoad(StringView extension) const {
        return extension == kHeightMapFileSuffix;
    }

    IntrusivePtr<IResource> HeightMapLoader::Load(PoolString path) {
        const auto realPath = CoreManager::GetFileSystem().ResolveContentPath(path.ToStringView());
        if (realPath.Empty()) {
            LOG_ERROR("HeightMapLoader: cannot open '{}'", path.ToStringView());
            return HeightMapResource::CreateFailed(path);
        }
        auto bytes = ReadFileBytes(realPath, kMaxHeightMapBytes);
        if (!bytes) {
            LOG_ERROR("HeightMapLoader: cannot read '{}': {}", path.ToStringView(), bytes.error());
            return HeightMapResource::CreateFailed(path);
        }
        return HeightMapResource::Create(path, std::move(*bytes));
    }

}  // namespace BECore
