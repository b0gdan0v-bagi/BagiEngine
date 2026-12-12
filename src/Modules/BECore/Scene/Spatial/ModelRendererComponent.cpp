#include "ModelRendererComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Generated/ModelRendererComponent.gen.hpp>

namespace BECore {

    namespace {

        struct Names {
            static constexpr auto baseColor = "baseColor"_intern;
            static constexpr auto normalMap = "normalMap"_intern;
        };

    }  // namespace

    void ModelRendererComponent::OnAttached() {
        ReloadModel();
        if (Scene* const scene = GetNode().TryGetScene()) {
            _system = &scene->GetOrMakeSystem<SceneSpatialSystem>();
            _system->AddModel(*this, {});
        }
    }

    void ModelRendererComponent::OnDetached() {
        if (_system != nullptr) {
            _system->RemoveModel(*this, {});
            _system = nullptr;
        }
    }

    void ModelRendererComponent::OnPropertyWritten(StringView field) {
        // An empty name is the inspector's: any field may have changed
        if ((field.empty() || field == "model") && _model != _loadedPath) {
            ReloadModel();
        } else if (field.empty() || field == "materialPath") {
            LoadChangedMaterial();
        }
    }

    void ModelRendererComponent::ReloadModel() {
        _loadedPath = _model;
        ++_loadCount;
        IntrusivePtr<ModelResource> loaded;
        if (!_model.Empty()) {
            // The loader or the resource manager logs why a model does not load: a line here would only repeat it
            const ResourceHandle<ModelResource> handle = CoreManager::GetResourceManager().Load<ModelResource>(_model.ToStringView());
            if (handle && handle->GetState() == ResourceState::Loaded) {
                loaded = handle.GetPtr();
            }
        }
        _resource = std::move(loaded);
        LoadChangedMaterial();
        if (_resource) {
            ResetToRest(_resource->GetData(), _pose);
            ComputeMatrices();
        } else {
            _pose.locals.clear();
            _nodeMatrices.clear();
            _palettes.clear();
            _arePoseBoundsStale = true;
        }
        if (_system != nullptr) {
            _system->OnModelChanged({});
        }
    }

    void ModelRendererComponent::LoadChangedMaterial() {
        if (_materialPath == _loadedMaterialPath) {
            return;
        }
        _loadedMaterialPath = _materialPath;
        _material = {};
        if (!_materialPath.Empty()) {
            _material = CoreManager::GetResourceManager().Load<MaterialResource>(_materialPath.ToStringView());
        }
        // The instances of the last fill borrow the material that was just let go
        if (_system != nullptr) {
            _system->OnModelChanged({});
        }
    }

    void ModelRendererComponent::OverrideMaterials(Span<MeshInstance> instances) const {
        if (!_material || _material->GetState() != ResourceState::Loaded) {
            return;
        }
        _material->Prepare();
        const bool namesBaseColor = _material->FindTexture(Names::baseColor) != nullptr;
        for (MeshInstance& instance : instances) {
            // Apply() leaves a texture that is there, so what the material names is left out
            Material surface;
            if (!namesBaseColor) {
                surface.texture = std::move(instance.material.texture);
                surface.uvRect = instance.material.uvRect;
            }
            _material->Apply(surface);
            // The model's normal map stays where the material gave none, unless the colour now lies in another part of its texture
            if (!surface.normalMap && surface.uvRect == instance.material.uvRect) {
                surface.normalMap = std::move(instance.material.normalMap);
                surface.normalScale *= instance.material.normalScale;
            }
            instance.material = std::move(surface);
        }
    }

    void ModelRendererComponent::SetPose(const ModelPose& pose) {
        if (!_resource || pose.locals.size() != _resource->GetData().nodes.size()) {
            return;
        }
        _pose = pose;
        ComputeMatrices();
    }

    void ModelRendererComponent::ComputeMatrices() {
        const ModelData& model = _resource->GetData();
        ComputeWorldMatrices(model, _pose, _nodeMatrices);
        _palettes.resize(model.skins.size());
        for (size_t i = 0; i < model.skins.size(); ++i) {
            ComputeSkinPalette(model.skins[i], GetNodeMatrices(), _palettes[i]);
        }
        _arePoseBoundsStale = true;
    }

    const Optional<ModelBounds>& ModelRendererComponent::GetPoseBounds() const {
        if (_arePoseBoundsStale) {
            _arePoseBoundsStale = false;
            _poseBounds.reset();
            if (_resource) {
                _poseBounds = ComputePosedBounds(_resource->GetData(), _resource->GetMeshBounds(), GetNodeMatrices(), GetSkinPalettes());
            }
        }
        return _poseBounds;
    }

}  // namespace BECore
