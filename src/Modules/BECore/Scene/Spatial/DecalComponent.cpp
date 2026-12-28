#include "DecalComponent.h"

#include <BECore/Config/XmlDocument.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Renderer/Material/MaterialAsset.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Scene/Spatial/SpatialWorld.h>
#include <Generated/DecalComponent.gen.hpp>
#include <cmath>

namespace BECore {

    namespace {

        bool IsSide(float value) {
            return std::isfinite(value) && value > 0.0f;
        }

        bool HasVolume(const Vec3& size) {
            return IsSide(size.x) && IsSide(size.y) && IsSide(size.z);
        }

    }  // namespace

    void DecalComponent::OnAttached() {
        ReloadTextures();
        if (Scene* const scene = GetNode().TryGetScene()) {
            _system = &scene->GetOrMakeSystem<SceneSpatialSystem>();
            _system->AddDecal(*this, {});
        }
    }

    void DecalComponent::OnDetached() {
        if (_system != nullptr) {
            _system->RemoveDecal(*this, {});
            _system = nullptr;
        }
    }

    void DecalComponent::OnPropertyWritten(StringView field) {
        // An empty name is the inspector's: any field may have changed
        if (field.empty() || field == "material") {
            LoadMaterial();
        }
    }

    void DecalComponent::CollectAssets(Vector<PoolString>& assets) const {
        MeshRendererComponent::CollectMaterialAssets(_material, assets);
    }

    void DecalComponent::ReloadTextures() {
        _surface = {};
        LoadMaterial();
    }

    void DecalComponent::LoadMaterial() {
        MeshRendererComponent::Load(_material, _surface, "DecalComponent");
        // The decals of the last fill borrow the material file that was just let go
        if (_system != nullptr) {
            _system->OnDecalMaterialChanged({});
        }
    }

    void DecalComponent::ReportProblems(const SceneNode& /*node*/, ComponentProblems& problems) const {
        if (!HasVolume(_size)) {
            problems.Add(ContentSeverity::Error, "size", "every side of the size must be above 0: nothing is drawn");
        }
        const FileSystem* const files = problems.GetFiles();
        if (_material.materialPath.Empty() || files == nullptr) {
            return;
        }
        // A file that is missing or does not read is the finding of the reference and of the loader
        const Path path = files->ResolveContentPath(_material.materialPath.ToStringView());
        const Optional<String> text = path.Empty() ? Optional<String>() : XmlDocument::ReadFileBytes(path);
        if (!text) {
            return;
        }
        if (const std::expected<MaterialAsset, Vector<String>> asset = ReadMaterialAsset(*text); asset && !asset->shader.Empty()) {
            problems.Add(ContentSeverity::Warning, "material", "a decal is drawn as the lit surface: the shader '{}' of the material is not used"_format(asset->shader.ToStringView()));
        }
    }

    Optional<Decal> DecalComponent::MakeDecal() const {
        if (!HasVolume(_size)) {
            return {};
        }
        return Decal{.model = GetSpatialWorld(GetNode()) * Mat4::Scale(_size),
                     .material = MeshRendererComponent::MakeMaterial(_material, _surface),
                     .blend = _surface.material ? _surface.material->GetAsset().blend : BlendMode::Alpha,
                     .order = _order,
                     .angleFadeStart = _angleFadeStart * kDegreesToRadians,
                     .angleFadeEnd = _angleFadeEnd * kDegreesToRadians,
                     .drawDistance = _drawDistance,
                     .fadeRange = _fadeRange};
    }

}  // namespace BECore
