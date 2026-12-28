#include "ModelLoader.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/GltfImport.h>
#include <BECore/Model/ModelResource.h>
#include <Generated/ModelLoader.gen.hpp>
#include <TaskSystem/Awaitables.h>

namespace BECore {

    std::expected<IntrusivePtr<ModelResource>, String> ReadModelFile(const FileSystem& fileSystem, PoolString path) {
        const Path realPath = fileSystem.ResolveContentPath(path.ToStringView());
        if (realPath.Empty()) {
            return std::unexpected(String("cannot open the file"));
        }
        const auto bytes = ReadFileBytes(realPath);
        if (!bytes) {
            return std::unexpected("cannot read the file: {}"_format(bytes.error()));
        }
        auto model = ImportGlb({bytes->data(), bytes->size()});
        if (!model) {
            return std::unexpected(std::move(model.error()));
        }
        for (const String& warning : model->warnings) {
            LOG_WARNING("Model '{}': {}", path.ToStringView(), warning);
        }
        return ModelResource::Create(path, std::move(*model));
    }

    bool ModelLoader::CanLoad(StringView extension) const {
        return extension == kModelFileSuffix;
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
        auto model = ReadModelFile(CoreManager::GetFileSystem(), path);
        if (!model) {
            LOG_ERROR("ModelLoader: '{}': {}", path.ToStringView(), model.error());
            return ModelResource::CreateFailed(path);
        }
        return std::move(*model);
    }

}  // namespace BECore
