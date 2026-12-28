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

    std::expected<MaterialAsset, Vector<String>> ReadMaterialFile(const FileSystem& fileSystem, StringView virtualPath) {
        const auto realPath = fileSystem.ResolveContentPath(virtualPath);
        if (realPath.Empty()) {
            return std::unexpected(Vector<String>{String("cannot open the file")});
        }
        const auto text = ReadTextFile(realPath, kMaxMaterialBytes);
        if (!text) {
            return std::unexpected(Vector<String>{String(text.error())});
        }
        return ReadMaterialAsset(*text);
    }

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
