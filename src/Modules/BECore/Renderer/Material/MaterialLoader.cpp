#include "MaterialLoader.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <Generated/MaterialLoader.gen.hpp>
#include <TaskSystem/Awaitables.h>

namespace BECore {

    namespace {

        /// A material is a few dozen lines; a larger file is refused before it is read
        constexpr size_t kMaxMaterialBytes = 64 * 1024;

    }  // namespace

    bool MaterialLoader::CanLoad(StringView extension) const {
        return extension == kMaterialFileSuffix;
    }

    Task<IntrusivePtr<IResource>> MaterialLoader::LoadAsync(PoolString path) {
        co_await SwitchToBackground(TaskPriority::Normal, BE_TASK_LABEL("Load material"));
        co_return LoadInternal(path);
    }

    IntrusivePtr<IResource> MaterialLoader::LoadSync(PoolString path) {
        return LoadInternal(path);
    }

    IntrusivePtr<MaterialResource> MaterialLoader::LoadInternal(PoolString path) {
        IntrusivePtr<MaterialResource> resource = New<MaterialResource>();
        const auto fail = [&resource, path](StringView reason) {
            LOG_ERROR("MaterialLoader: '{}': {}", path.ToStringView(), reason);
            resource->SetFailed(path);
        };

        const auto realPath = CoreManager::GetFileSystem().ResolvePath(path.ToStringView());
        if (realPath.Empty()) {
            fail("cannot open the file");
            return resource;
        }
        const auto text = ReadTextFile(realPath, kMaxMaterialBytes);
        if (!text) {
            fail(text.error());
            return resource;
        }
        auto asset = ReadMaterialAsset(*text);
        if (!asset) {
            for (const String& finding : asset.error()) {
                fail(finding);
            }
            return resource;
        }
        resource->SetLoaded(path, std::move(*asset));
        LOG_INFO("MaterialLoader: loaded '{}'", path.ToStringView());
        return resource;
    }

}  // namespace BECore
