#pragma once

#include <BECore/Renderer/Material/MaterialAsset.h>
#include <BECore/Resource/IResourceLoader.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class FileSystem;
    class MaterialResource;

    /// The asset of the material file at @p virtualPath of @p fileSystem, or why it does not read, a line each
    [[nodiscard]] std::expected<MaterialAsset, Vector<String>> ReadMaterialFile(const FileSystem& fileSystem, StringView virtualPath);

    /**
     * @brief Loads `.material.xml` files into MaterialResource.
     *
     * Reads and parses only (no shader is asked for and no GPU is touched), so it may run on a pool thread. A file that does not read gives a
     * `Failed` resource with its findings logged, which ResourceManager caches, so they are said once.
     */
    class MaterialLoader : public IResourceLoader {
        BE_CLASS(MaterialLoader)
    public:
        MaterialLoader() = default;
        ~MaterialLoader() override = default;

        bool CanLoad(StringView extension) const override;
        Task<IntrusivePtr<IResource>> LoadAsync(PoolString path) override;
        IntrusivePtr<IResource> LoadSync(PoolString path) override;

        bool LoadsOnAnyThread() const override {
            return true;
        }

    private:
        IntrusivePtr<MaterialResource> LoadInternal(PoolString path);
    };

}  // namespace BECore
