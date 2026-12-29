#pragma once

#include <BECore/Resource/BackgroundResourceLoader.h>

namespace BECore {

    class FileSystem;
    class ModelResource;

    inline constexpr StringView kModelFileSuffix{".glb"};

    /// The model of the `.glb` at the virtual path @p path, read now and not cached, or one sentence saying why there is none. Logs what the import left out
    [[nodiscard]] std::expected<IntrusivePtr<ModelResource>, String> ReadModelFile(const FileSystem& fileSystem, PoolString path);

    /**
     * @brief Loads .glb files into ModelResource resources.
     *
     * CPU only, so it may run on a pool thread (`LoadAsync`). Logs why a file does not load, and what the import left out of one that does.
     */
    class ModelLoader : public BackgroundResourceLoader {
        BE_CLASS(ModelLoader)
    public:
        ModelLoader();
        ~ModelLoader() override = default;

        bool CanLoad(StringView extension) const override;

    private:
        IntrusivePtr<IResource> Load(PoolString path) override;
    };

}  // namespace BECore
