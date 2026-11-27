#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/Singleton.h>
#include <cstdint>

namespace BECore {

    /// The texture files of one mount point, as of the last time they were listed
    struct TextureAssets {
        Vector<PoolString> paths;  ///< virtual, in the order of `FileSystem::EnumerateFiles`
        uint32_t version = 0;      ///< moves each time the mount is listed; never 0 in what a read answers
    };

    /**
     * @brief The one list of the texture files a panel offers to pick from, shared so that a rescan asked in one panel reaches every other
     *
     * Listed per mount from `CoreManager::GetFileSystem()` and kept until a rescan: a reader that makes something of the paths makes it again when
     * `version` moved. A test that mounts folders of its own rescans before it reads, or destroys the instance. Main thread only.
     */
    class TextureAssetList : public Singleton<TextureAssetList> {
    public:
        /// The textures of @p mount, listed now only if they never were. The reference lives as long as the instance; a rescan changes its content
        [[nodiscard]] const TextureAssets& Read(PoolString mount);

        /// Lists the textures of @p mount again
        const TextureAssets& Rescan(PoolString mount);

    private:
        HashMap<PoolString, TextureAssets> _mounts;
    };

}  // namespace BECore
