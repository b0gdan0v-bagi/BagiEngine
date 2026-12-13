#include "MaterialPreview.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Math/Mat4.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Resource/ResourceManager.h>
#include <numbers>

namespace BECore {

    namespace {

        struct Names {
            static constexpr auto shape = "a shape of a material preview"_intern;
        };

        constexpr float kSphereRadius = 0.5f;  // as wide as the unit cube
        constexpr uint32_t kSphereSegments = 64;
        constexpr uint32_t kSphereRings = 32;
        constexpr Vec2 kQuadSize{1.0f, 1.0f};
        // Radians: so that three sides of the cube are seen
        constexpr float kAsideYaw = 0.6f;
        constexpr float kAbovePitch = 0.45f;

        /// A model of one mesh, its node turned by @p turn
        IntrusivePtr<ModelResource> MakeModel(MeshData mesh, const Optional<Mat4>& turn = {}) {
            ModelData data;
            data.meshes.emplace_back().primitives.emplace_back().mesh = std::move(mesh);
            ModelNode& node = data.nodes.emplace_back();
            node.mesh = 0u;
            node.matrix = turn;
            return ModelResource::Create(Names::shape, std::move(data));
        }

        /// @p shape is not `Model`
        IntrusivePtr<ModelResource> MakeShape(MaterialPreviewShape shape) {
            switch (shape) {
                case MaterialPreviewShape::Cube:
                    return MakeModel(MakeUnitCube());
                case MaterialPreviewShape::Quad:
                    // A plane faces +Y with v along +Z: a quarter turn about X faces it to +Z with v down
                    return MakeModel(MakePlane(kQuadSize), Mat4::RotationX(std::numbers::pi_v<float> * 0.5f));
                default:
                    return MakeModel(MakeSphere(kSphereRadius, kSphereSegments, kSphereRings));
            }
        }

    }  // namespace

    MaterialPreview::MaterialPreview(PoolString path) : _material(CoreManager::GetResourceManager().Load<MaterialResource>(path.ToStringView())), _view(MakeShape(MaterialPreviewShape::Sphere)) {
        _view.SetMaterial(_material.GetPtr());
        _view.SetView(kAsideYaw, kAbovePitch);
    }

    void MaterialPreview::SetShape(MaterialPreviewShape shape) {
        if (shape == _shape) {
            return;
        }
        _shape = shape;
        ShowShape();
        const bool isSolid = shape == MaterialPreviewShape::Sphere || shape == MaterialPreviewShape::Cube;
        _view.SetView(isSolid ? kAsideYaw : 0.0f, isSolid ? kAbovePitch : 0.0f);
    }

    void MaterialPreview::SetModelPath(PoolString path) {
        if (path == _modelPath) {
            return;
        }
        _modelPath = path;
        if (_shape == MaterialPreviewShape::Model) {
            ShowShape();
        }
    }

    void MaterialPreview::ShowShape() {
        _problem = {};  // it may be the view's, which a swap drops
        if (_shape != MaterialPreviewShape::Model) {
            _view.SetModel(MakeShape(_shape));
        } else if (!_modelPath.Empty()) {
            _view.SetModel(CoreManager::GetResourceManager().Load<ModelResource>(_modelPath.ToStringView()).GetPtr());
            _view.SelectClip(std::nullopt);
        }
    }

    const IRenderTarget* MaterialPreview::Render(IRenderer& renderer, const Lights3D& lights) {
        if (!_material || _material->GetState() != ResourceState::Loaded) {
            _problem = kNoMaterial;
            return nullptr;
        }
        if (_shape == MaterialPreviewShape::Model && _modelPath.Empty()) {
            _problem = kNoModel;
            return nullptr;
        }
        _view.SetLights(lights);
        const IRenderTarget* const target = _view.Render(renderer);
        _problem = _view.GetProblem();
        return target;
    }

}  // namespace BECore
