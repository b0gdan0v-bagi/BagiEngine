#pragma once

#include <BECore/Model/ModelData.h>
#include <BECore/Model/ModelPickBounds.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Resource/IResource.h>

namespace BECore {

    /**
     * @brief A model file read into memory (ModelLoader: .glb).
     *
     * Immutable once made, so the pool thread that loads it and its readers never race. A model that failed to load is Failed with no content.
     */
    class ModelResource : public IResource {
        BE_CLASS(ModelResource)
    public:
        ModelResource() = default;
        ~ModelResource() override = default;

        [[nodiscard]] static IntrusivePtr<ModelResource> Create(PoolString path, ModelData data);
        [[nodiscard]] static IntrusivePtr<ModelResource> CreateFailed(PoolString path);

        ResourceState GetState() const override;
        PoolString GetPath() const override;
        uint64_t GetMemoryUsage() const override;
        PoolString GetTypeName() const override;

        /// Empty for a failed model
        [[nodiscard]] const ModelData& GetData() const {
            return _data;
        }

        /// ComputeMeshBounds() of the data, made with it
        [[nodiscard]] const ModelMeshBounds& GetMeshBounds() const {
            return _meshBounds;
        }

    private:
        PoolString _path;
        ResourceState _state = ResourceState::Unloaded;
        ModelData _data;
        ModelMeshBounds _meshBounds;
    };

}  // namespace BECore
