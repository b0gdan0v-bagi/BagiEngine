#include "ModelLoader.h"

#include <BECore/File/File.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/GltfImport.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/Resource/ContentRead.h>
#include <Generated/ModelLoader.gen.hpp>

namespace BECore {

    std::expected<IntrusivePtr<ModelResource>, String> ReadModelFile(const FileSystem& fileSystem, PoolString path) {
        const auto bytes = ReadContentBytes(fileSystem, path.ToStringView(), kDefaultMaxFileBytes);
        if (!bytes) {
            if (bytes.error().failure == ContentReadFailure::NotAFile) {
                return std::unexpected(String("cannot open the file"));
            }
            return std::unexpected("cannot read the file: {}"_format(bytes.error().reason));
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

    ModelLoader::ModelLoader() : BackgroundResourceLoader(BE_TASK_LABEL("Load model")) {}

    bool ModelLoader::CanLoad(StringView extension) const {
        return extension == kModelFileSuffix;
    }

    IntrusivePtr<IResource> ModelLoader::Load(PoolString path) {
        BE_PROFILE_SCOPE("ModelLoader::Load");
        auto model = ReadModelFile(CoreManager::GetFileSystem(), path);
        if (!model) {
            LOG_ERROR("ModelLoader: '{}': {}", path.ToStringView(), model.error());
            return ModelResource::CreateFailed(path);
        }
        return std::move(*model);
    }

}  // namespace BECore
