#include "HeightMapLoader.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Terrain/HeightMapResource.h>
#include <Generated/HeightMapLoader.gen.hpp>
#include <TaskSystem/Awaitables.h>

namespace BECore {

    bool HeightMapLoader::CanLoad(StringView extension) const {
        return extension == kHeightMapFileSuffix;
    }

    Task<IntrusivePtr<IResource>> HeightMapLoader::LoadAsync(PoolString path) {
        co_await SwitchToBackground(TaskPriority::Normal, BE_TASK_LABEL("Load height map"));
        co_return LoadInternal(path);
    }

    IntrusivePtr<IResource> HeightMapLoader::LoadSync(PoolString path) {
        return LoadInternal(path);
    }

    IntrusivePtr<HeightMapResource> HeightMapLoader::LoadInternal(PoolString path) {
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
