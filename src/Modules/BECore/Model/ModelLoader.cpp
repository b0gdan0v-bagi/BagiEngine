#include "ModelLoader.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/GltfImport.h>
#include <BECore/Model/ModelResource.h>
#include <Generated/ModelLoader.gen.hpp>
#include <TaskSystem/Awaitables.h>

namespace BECore {

    bool ModelLoader::CanLoad(StringView extension) const {
        return extension == ".glb";
    }

    Task<IntrusivePtr<IResource>> ModelLoader::LoadAsync(PoolString path) {
        co_await SwitchToBackground(TaskPriority::Normal, BE_TASK_LABEL("Load model"));
        co_return LoadInternal(path);
    }

    IntrusivePtr<IResource> ModelLoader::LoadSync(PoolString path) {
        return LoadInternal(path);
    }

    IntrusivePtr<ModelResource> ModelLoader::LoadInternal(PoolString path) {
        BE_PROFILE_SCOPE("ModelLoader::Load");
        const auto realPath = CoreManager::GetFileSystem().ResolvePath(path.ToStringView());
        if (realPath.Empty()) {
            LOG_ERROR("ModelLoader: cannot open '{}'", path.ToStringView());
            return ModelResource::CreateFailed(path);
        }
        const auto bytes = ReadFileBytes(realPath);
        if (!bytes) {
            LOG_ERROR("ModelLoader: cannot read '{}': {}", path.ToStringView(), bytes.error());
            return ModelResource::CreateFailed(path);
        }

        auto model = ImportGlb({bytes->data(), bytes->size()});
        if (!model) {
            LOG_ERROR("ModelLoader: '{}': {}", path.ToStringView(), model.error());
            return ModelResource::CreateFailed(path);
        }
        for (const String& warning : model->warnings) {
            LOG_WARNING("ModelLoader: '{}': {}", path.ToStringView(), warning);
        }
        return ModelResource::Create(path, std::move(*model));
    }

}  // namespace BECore
