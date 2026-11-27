#include "TextureAssetList.h"

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <Widgets/AssetBrowser/AssetCatalog.h>

namespace BECore {

    const TextureAssets& TextureAssetList::Read(PoolString mount) {
        const auto listed = _mounts.find(mount);
        return listed != _mounts.end() ? listed->second : Rescan(mount);
    }

    const TextureAssets& TextureAssetList::Rescan(PoolString mount) {
        const Vector<PoolString> found = CoreManager::GetFileSystem().EnumerateFiles(mount, GetTextureExtensions());
        TextureAssets& assets = _mounts[mount];
        assets.paths.assign(found.begin(), found.end());
        ++assets.version;
        return assets;
    }

}  // namespace BECore
