#include "MaterialLoader.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Resource/ContentRead.h>
#include <Generated/MaterialLoader.gen.hpp>

namespace BECore {

    namespace {

        /// A material is a few dozen lines; a larger file is refused before it is read
        constexpr size_t kMaxMaterialBytes = 64 * 1024;

    }  // namespace

    std::expected<MaterialAsset, Vector<String>> ReadMaterialFile(const FileSystem& fileSystem, StringView virtualPath) {
        const auto text = ReadContentText(fileSystem, virtualPath, kMaxMaterialBytes);
        if (!text) {
            const bool notAFile = text.error().failure == ContentReadFailure::NotAFile;
            return std::unexpected(Vector<String>{notAFile ? String("cannot open the file") : text.error().reason});
        }
        return ReadMaterialAsset(*text);
    }

    MaterialLoader::MaterialLoader() : BackgroundResourceLoader(BE_TASK_LABEL("Load material")) {}

    bool MaterialLoader::CanLoad(StringView extension) const {
        return extension == kMaterialFileSuffix;
    }

    IntrusivePtr<IResource> MaterialLoader::Load(PoolString path) {
        IntrusivePtr<MaterialResource> resource = New<MaterialResource>();
        const auto fail = [&resource, path](StringView reason) {
            LOG_ERROR("MaterialLoader: '{}': {}", path.ToStringView(), reason);
            resource->SetFailed(path);
        };

        auto asset = ReadMaterialFile(CoreManager::GetFileSystem(), path.ToStringView());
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
