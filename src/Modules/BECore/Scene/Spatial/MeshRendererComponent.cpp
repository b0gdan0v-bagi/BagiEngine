#include "MeshRendererComponent.h"

#include <BECore/GameManager/CoreManager.h>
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

        /// @p source, in texels of @p texture, as a part of it in UV units; the whole texture for an empty rect
        Rect UvRectOf(const Rect& source, const ITexture& texture) {
            const float width = texture.GetWidth();
            const float height = texture.GetHeight();
            if (source.w <= 0.0f || source.h <= 0.0f || width <= 0.0f || height <= 0.0f) {
                return {0.0f, 0.0f, 1.0f, 1.0f};
            }
            return {source.x / width, source.y / height, source.w / width, source.h / height};
        }

    }  // namespace

    void MeshRendererComponent::OnAttached() {
        ReloadTextures();
        if (Scene* const scene = GetNode().TryGetScene()) {
            _system = &scene->GetOrMakeSystem<SceneSpatialSystem>();
            _system->AddRenderer(*this, {});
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
        }
        return key;
    }

    void MeshRendererComponent::OnPropertyWritten(StringView field) {
        // An empty name is the inspector's: any field may have changed
        if (field.empty() || field == "material" || field == "faceMaterial") {
            LoadChangedTextures();
        }
    }

    void MeshRendererComponent::ReportProblems(const SceneNode& /*node*/, ComponentProblems& problems) const {
        const SpatialMeshKey key = GetMeshKey();
        const bool isPlane = key.shape == MeshShape::Plane;
        if (!(key.size.x > 0.0f && key.size.z > 0.0f && (isPlane || key.size.y > 0.0f))) {
            problems.Add(ContentSeverity::Error, "size", isPlane ? "x and z of the size must be above 0: nothing is drawn" : "every side of the size must be above 0: nothing is drawn");
        }
    }

    void MeshRendererComponent::ReloadTextures() {
        _bodyTexture = {};
        _faceTexture = {};
        LoadChangedTextures();
    }

    void MeshRendererComponent::LoadChangedTextures() {
        Load(_material, _bodyTexture);
        Load(_faceMaterial ? *_faceMaterial : MeshRendererMaterial{}, _faceTexture);
    }

    void MeshRendererComponent::Load(const MeshRendererMaterial& material, LoadedTexture& loaded) {
        if (material.spriteId == loaded.spriteId && material.texturePath == loaded.texturePath) {
            return;
        }
        loaded = {material.spriteId, material.texturePath};

        PoolString path = material.texturePath;
        Rect source{};
        if (!material.spriteId.Empty()) {
            if (const SpriteEntry* const sprite = CoreManager::GetTextureLibrary().GetSprite(material.spriteId)) {
                path = sprite->texturePath;
                source = sprite->srcRect;
            } else {
                LOG_ERROR("MeshRendererComponent: sprite '{}' not found in TextureLibrary", material.spriteId.ToStringView());
            }
        }
        if (path.Empty()) {
            return;
        }
        loaded.texture = CoreManager::GetResourceManager().Load<ITexture>(path.ToStringView());
        if (!loaded.texture) {
            LOG_ERROR("MeshRendererComponent: failed to load texture '{}'", path.ToStringView());
            return;
        }
        loaded.uvRect = UvRectOf(source, *loaded.texture);
    }

    Material MeshRendererComponent::MakeMaterial(const MeshRendererMaterial& material, const LoadedTexture& loaded) {
        return {loaded.texture.GetPtr(), material.tint, loaded.uvRect};
    }

    Material MeshRendererComponent::MakeBodyMaterial() const {
        return MakeMaterial(_material, _bodyTexture);
    }

    Material MeshRendererComponent::MakeFaceMaterial() const {
        return _faceMaterial ? MakeMaterial(*_faceMaterial, _faceTexture) : MakeBodyMaterial();
    }

}  // namespace BECore
