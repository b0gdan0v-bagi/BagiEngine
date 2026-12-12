#include "ModelResource.h"

#include <Generated/ModelResource.gen.hpp>

namespace BECore {

    namespace {

        template <typename TContainer>
        uint64_t HeapBytes(const TContainer& values) {
            return values.capacity() * sizeof(typename TContainer::value_type);
        }

        uint64_t HeapBytesOf(const ModelData& data) {
            uint64_t bytes = HeapBytes(data.meshes) + HeapBytes(data.materials) + HeapBytes(data.images) + HeapBytes(data.nodes) + HeapBytes(data.skins) + HeapBytes(data.clips) +
                             HeapBytes(data.lods) + HeapBytes(data.warnings);
            for (const ModelMesh& mesh : data.meshes) {
                bytes += HeapBytes(mesh.primitives);
                for (const ModelPrimitive& primitive : mesh.primitives) {
                    bytes += HeapBytes(primitive.mesh.vertices) + HeapBytes(primitive.mesh.indices) + HeapBytes(primitive.influences);
                }
            }
            for (const ModelImage& image : data.images) {
                bytes += HeapBytes(image.bytes);
            }
            for (const ModelSkin& skin : data.skins) {
                bytes += HeapBytes(skin.joints) + HeapBytes(skin.inverseBindMatrices);
            }
            for (const ModelClip& clip : data.clips) {
                bytes += HeapBytes(clip.channels);
                for (const ModelChannel& channel : clip.channels) {
                    bytes += HeapBytes(channel.times) + HeapBytes(channel.values);
                }
            }
            for (const ModelLod& lod : data.lods) {
                bytes += HeapBytes(lod.levels) + HeapBytes(lod.screenSizes);
            }
            for (const String& warning : data.warnings) {
                bytes += HeapBytes(warning);
            }
            return bytes;
        }

    }  // namespace

    IntrusivePtr<ModelResource> ModelResource::Create(PoolString path, ModelData data) {
        auto model = New<ModelResource>();
        model->_path = path;
        model->_data = std::move(data);
        model->_meshBounds = ComputeMeshBounds(model->_data);
        model->_state = ResourceState::Loaded;
        return model;
    }

    IntrusivePtr<ModelResource> ModelResource::CreateFailed(PoolString path) {
        auto model = New<ModelResource>();
        model->_path = path;
        model->_state = ResourceState::Failed;
        return model;
    }

    ResourceState ModelResource::GetState() const {
        return _state;
    }

    PoolString ModelResource::GetPath() const {
        return _path;
    }

    uint64_t ModelResource::GetMemoryUsage() const {
        uint64_t bounds = HeapBytes(_meshBounds);
        for (const Vector<ModelPrimitiveBounds>& mesh : _meshBounds) {
            bounds += HeapBytes(mesh);
            for (const ModelPrimitiveBounds& primitive : mesh) {
                bounds += HeapBytes(primitive.joints);
            }
        }
        return sizeof(ModelResource) + HeapBytesOf(_data) + bounds;
    }

    PoolString ModelResource::GetTypeName() const {
        return "ModelResource"_intern;
    }

}  // namespace BECore
