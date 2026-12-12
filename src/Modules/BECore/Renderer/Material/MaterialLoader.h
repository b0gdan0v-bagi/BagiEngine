#pragma once

#include <BECore/Resource/IResourceLoader.h>

namespace BECore {

    class MaterialResource;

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

    private:
        IntrusivePtr<MaterialResource> LoadInternal(PoolString path);
    };

}  // namespace BECore
