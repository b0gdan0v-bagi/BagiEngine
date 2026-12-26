#include "MeshRendererComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Material/SurfacePicture.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Generated/MeshRendererComponent.gen.hpp>
#include <cmath>

namespace BECore {

    namespace {

        float FiniteOrZero(float value) {
            return std::isfinite(value) ? value : 0.0f;
        }

    }  // namespace

    void MeshRendererComponent::OnAttached() {
        ReloadTextures();
        if (Scene* const scene = GetNode().TryGetScene()) {
            _system = &scene->GetOrMakeSystem<SceneSpatialSystem>();
            _motionOwner = _system->AddRenderer(*this, {});
        }
    }

    void MeshRendererComponent::OnDetached() {
        if (_system != nullptr) {
            _system->RemoveRenderer(*this, {});
            _system = nullptr;
        }
    }

    SpatialMeshKey MeshRendererComponent::GetMeshKey() const {
        SpatialMeshKey key{_shape, {FiniteOrZero(_size.x), FiniteOrZero(_size.y), FiniteOrZero(_size.z)}};
        if (_shape == MeshShape::Plane) {
            key.size.y = 0.0f;
        } else if (_shape == MeshShape::RoundedBox) {
            key.radius = FiniteOrZero(_radius);
            key.segments = _segments;
        } else if (_shape == MeshShape::Sphere) {
            key.segments = _segments;
        }
        return key;
    }

    void MeshRendererComponent::OnPropertyWritten(StringView field) {
        // An empty name is the inspector's: any field may have changed
        if (field.empty() || field == "material" || field == "faceMaterial") {
            LoadChanged();
        }
    }

    void MeshRendererComponent::ReportProblems(const SceneNode& /*node*/, ComponentProblems& problems) const {
        const SpatialMeshKey key = GetMeshKey();
        const bool isPlane = key.shape == MeshShape::Plane;
        if (!key.HasGeometry()) {
            problems.Add(ContentSeverity::Error, "size", isPlane ? "x and z of the size must be above 0: nothing is drawn" : "every side of the size must be above 0: nothing is drawn");
        }
    }

    void MeshRendererComponent::CollectAssets(Vector<PoolString>& assets) const {
        CollectMaterialAssets(_material, assets);
        if (_faceMaterial) {
            CollectMaterialAssets(*_faceMaterial, assets);
        }
    }

    void MeshRendererComponent::CollectMaterialAssets(const MeshRendererMaterial& material, Vector<PoolString>& assets) {
        assets.push_back(CoreManager::GetTextureLibrary().FindTexturePath(material.spriteId, material.texturePath));
        assets.push_back(material.materialPath);
    }

    void MeshRendererComponent::ReloadTextures() {
        _body = {};
        _face = {};
        LoadChanged();
    }

    void MeshRendererComponent::LoadChanged() {
        constexpr StringView owner = "MeshRendererComponent";
        Load(_material, _body, owner);
        Load(_faceMaterial ? *_faceMaterial : MeshRendererMaterial{}, _face, owner);
        // The instances of the last fill borrow the material files that were just let go
        if (_system != nullptr) {
            _system->OnMaterialChanged({});
        }
    }

    void MeshRendererComponent::Load(const MeshRendererMaterial& material, LoadedPart& loaded, StringView owner) {
        if (material.spriteId != loaded.spriteId || material.texturePath != loaded.texturePath) {
            SurfacePicture picture = LoadSurfacePicture(material.spriteId, material.texturePath, owner);
            loaded.spriteId = material.spriteId;
            loaded.texturePath = material.texturePath;
            loaded.texture = std::move(picture.texture);
            loaded.uvRect = picture.uvRect;
        }
        if (material.materialPath != loaded.materialPath) {
            loaded.materialPath = material.materialPath;
            loaded.material = {};
            if (!material.materialPath.Empty()) {
                loaded.material = CoreManager::GetResourceManager().Load<MaterialResource>(material.materialPath.ToStringView());
            }
        }
    }

    Material MeshRendererComponent::MakeMaterial(const MeshRendererMaterial& material, const LoadedPart& loaded) {
        Material surface{loaded.texture.GetPtr(), material.tint, loaded.uvRect};
        if (loaded.material) {
            loaded.material->Apply(surface);
        }
        return surface;
    }

    Material MeshRendererComponent::MakeBodyMaterial() const {
        return MakeMaterial(_material, _body);
    }

    Material MeshRendererComponent::MakeFaceMaterial() const {
        return _faceMaterial ? MakeMaterial(*_faceMaterial, _face) : MakeBodyMaterial();
    }

}  // namespace BECore
