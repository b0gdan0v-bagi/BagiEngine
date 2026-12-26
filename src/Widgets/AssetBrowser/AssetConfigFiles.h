#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/Singleton.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief The files of the loaded configs, which `AssetCatalog` lists as `Config` whatever their extension and mount
     *
     * A cooked config and a document of a content root on another mount are no files the catalog's own listing finds. Main thread only.
     */
    class IAssetConfigFiles {
    public:
        virtual ~IAssetConfigFiles() = default;

        /// Appends the virtual path of each loaded config's file
        virtual void AppendConfigFiles(Vector<PoolString>& out) const = 0;
    };

    class AssetConfigFilesRegistry;

    /// The registration of the config files; it ends with the handle. Move-only. A registration after replaces this one, whose handle then unregisters nothing
    class AssetConfigFilesHandle {
    public:
        AssetConfigFilesHandle() = default;
        ~AssetConfigFilesHandle();

        AssetConfigFilesHandle(const AssetConfigFilesHandle&) = delete;
        AssetConfigFilesHandle& operator=(const AssetConfigFilesHandle&) = delete;
        AssetConfigFilesHandle(AssetConfigFilesHandle&& other) noexcept;
        AssetConfigFilesHandle& operator=(AssetConfigFilesHandle&& other) noexcept;

        /// Unregisters now
        void Reset();

    private:
        friend class AssetConfigFilesRegistry;
        explicit AssetConfigFilesHandle(uint64_t token) : _token(token) {}

        uint64_t _token = 0;
    };

    /// The one list of config files of the editor
    class AssetConfigFilesRegistry : public Singleton<AssetConfigFilesRegistry> {
    public:
        AssetConfigFilesRegistry() = default;

        /// Makes @p files the one the catalog reads; it must outlive the handle
        [[nodiscard]] AssetConfigFilesHandle Register(const IAssetConfigFiles& files);

        /// The registered list, or null
        [[nodiscard]] const IAssetConfigFiles* Get() const {
            return _files;
        }

    private:
        friend class AssetConfigFilesHandle;

        void Unregister(uint64_t token);

        const IAssetConfigFiles* _files = nullptr;
        uint64_t _token = 0;
        uint64_t _nextToken = 1;
    };

}  // namespace BECore
