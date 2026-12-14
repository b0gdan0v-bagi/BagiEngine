#include "MaterialPreview.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Math/Mat4.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Resource/ResourceManager.h>
#include <EASTL/algorithm.h>
#include <cmath>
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
        // The generated picture: a disc with room around it for what a shader draws outside the opaque part
        constexpr uint32_t kDiscSide = 128;
        constexpr float kDiscRadius = 48.0f;
        /// The quarters of the disc, so that a shader that takes colour away or shifts it shows
        constexpr Array<Color, 4> kQuarters = {Color{230, 70, 60, 255}, Color{80, 180, 80, 255}, Color{60, 120, 230, 255}, Color{240, 200, 60, 255}};
        /// Behind the picture. Opaque: ImGui blends the target over the window, which would darken the soft edges of a target with alpha
        constexpr Color kBackground{30, 30, 34, 255};

        IntrusivePtr<ITexture> MakeDisc(IRenderer& renderer) {
            constexpr float kCentre = static_cast<float>(kDiscSide) * 0.5f;
            Vector<Color> texels;
            texels.reserve(static_cast<size_t>(kDiscSide) * kDiscSide);
            for (uint32_t y = 0; y < kDiscSide; ++y) {
                for (uint32_t x = 0; x < kDiscSide; ++x) {
                    const float dx = static_cast<float>(x) + 0.5f - kCentre;
                    const float dy = static_cast<float>(y) + 0.5f - kCentre;
                    // The clear texels keep the colour of their quarter, so a filtered edge does not darken
                    Color texel = kQuarters[(dx < 0.0f ? 0u : 1u) + (dy < 0.0f ? 0u : 2u)];
                    const float coverage = eastl::clamp(kDiscRadius - std::sqrt(dx * dx + dy * dy) + 0.5f, 0.0f, 1.0f);
                    texel.a = static_cast<uint8_t>(coverage * 255.0f + 0.5f);
                    texels.push_back(texel);
                }
            }
            return renderer.CreateTexture(reinterpret_cast<const uint8_t*>(texels.data()), kDiscSide, kDiscSide);
        }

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
        Subscribe<RenderEvents::DeviceResetEvent, &MaterialPreview::OnDeviceReset>(this);
    }

    MaterialPreview::~MaterialPreview() {
        ReleaseGenerated();
    }

    void MaterialPreview::OnDeviceReset(const RenderEvents::DeviceResetEvent& event) {
        // A texture made from pixels is one the renderer cannot make again; a reset of the render targets alone leaves it
        if (!event.targetsOnly) {
            ReleaseGenerated();
        }
    }

    void MaterialPreview::ReleaseGenerated() {
        if (_generated) {
            const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer();
            if (renderer && renderer->GetId() == _rendererId) {
                renderer->WaitIdle();
            }
            _generated.Reset();
        }
        _isGeneratedAsked = false;
    }

    bool MaterialPreview::IsSpriteMaterial() {
        return _material && _material->FitsSprite();
    }

    void MaterialPreview::SetPicturePath(PoolString path) {
        if (path == _picturePath) {
            return;
        }
        _picturePath = path;
        _picked = {};
        if (!path.Empty()) {
            _picked = CoreManager::GetResourceManager().Load<ITexture>(path.ToStringView());
        }
    }

    void MaterialPreview::ReleaseTarget() {
        _view.ReleaseTarget();
        _spriteTarget.Reset();
        _isTargetAsked = false;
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
        _note = {};
        if (!_material || _material->GetState() != ResourceState::Loaded) {
            _problem = kNoMaterial;
            return nullptr;
        }
        // A sprite shader is no surface shader, so the 3D path would refuse it
        if (_material->FitsSprite()) {
            return RenderPicture(renderer);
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

    const IRenderTarget* MaterialPreview::RenderPicture(IRenderer& renderer) {
        _problem = {};
        if (renderer.GetId() != _rendererId) {
            ReleaseGenerated();
            _spriteTarget.Reset();
            _isTargetAsked = false;
            _rendererId = renderer.GetId();
        }
        if (!_isTargetAsked) {
            _isTargetAsked = true;
            _spriteTarget = renderer.CreateRenderTarget(kSpriteSide, kSpriteSide);
        }
        if (!_spriteTarget) {
            _problem = kNoTarget;
            return nullptr;
        }
        if (_picturePath.Empty() && !_isGeneratedAsked) {
            _isGeneratedAsked = true;
            _generated = MakeDisc(renderer);
        }
        ITexture* const picture = _picturePath.Empty() ? _generated.Get() : _picked.Get();
        if (picture == nullptr || picture->GetWidth() <= 0.0f || picture->GetHeight() <= 0.0f) {
            _problem = kNoPicture;
            return nullptr;
        }
        if (!renderer.CanDrawMaterials()) {
            _note = kNoMaterials;
        }

        constexpr float kSide = static_cast<float>(kSpriteSide);
        const float scale = kSide / eastl::max(picture->GetWidth(), picture->GetHeight());
        const float width = picture->GetWidth() * scale;
        const float height = picture->GetHeight() * scale;
        renderer.Clear(kBackground);  // names the colour of the pass, so before the target is set
        renderer.SetRenderTarget(_spriteTarget.Get());
        const ViewTransform view = renderer.GetViewTransform();
        const float opacity = renderer.GetOpacity();
        renderer.SetViewTransform({});
        renderer.SetOpacity(1.0f);
        {
            const ScopedBlendMode blend(renderer, BlendMode::Alpha);
            const ScopedDrawMaterial material(renderer, _material.Get(), _values);
            renderer.DrawTexture(*picture, nullptr, (kSide - width) * 0.5f, (kSide - height) * 0.5f, width, height);
        }
        renderer.SetViewTransform(view);
        renderer.SetOpacity(opacity);
        renderer.UnsetRenderTarget();
        return _spriteTarget.Get();
    }

}  // namespace BECore
