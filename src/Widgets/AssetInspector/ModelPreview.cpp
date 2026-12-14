#include "ModelPreview.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/ModelAnimator.h>
#include <BECore/Model/ModelPickBounds.h>
#include <BECore/Model/ModelPose.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Resource/ResourceManager.h>
#include <EASTL/algorithm.h>
#include <cmath>
#include <numbers>

namespace BECore {

    namespace {

        struct Names {
            static constexpr auto pass = "ModelPreview"_intern;
        };

        constexpr StringView kNoMesh = "The model has no mesh to draw";
        constexpr StringView kNoTarget = "The renderer cannot make a target to draw the model into";

        constexpr Color kBackground{48, 48, 56, 255};

        constexpr float kFovY = std::numbers::pi_v<float> / 5.0f;  // narrow, so a figure is not distorted by being near
        constexpr float kFrameMargin = 1.05f;                      // of the distance at which the sphere around the box just fits
        // Of the distance to the middle of the box. Generous, because a clip may walk far out of the box of the rest pose
        constexpr float kNearShare = 0.01f;
        constexpr float kFarShare = 10.0f;
        constexpr float kMaxPitch = 1.5f;                                       // radians: at a pole the camera's up has no direction
        constexpr float kFallbackRadius = 0.5f * std::numbers::sqrt3_v<float>;  // of a unit box
        constexpr float kLightAside = 0.5f;                                     // the light comes from over the viewer's left shoulder
        constexpr float kLightDown = 0.7f;
        constexpr float kAmbientIntensity = 0.35f;

        bool IsFinite(const Vec3& value) {
            return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
        }

    }  // namespace

    struct ModelPreview::Model {
        explicit Model(IntrusivePtr<ModelResource> loaded) : resource(std::move(loaded)), animator(resource->GetData()) {}

        [[nodiscard]] const ModelData& Data() const {
            return resource->GetData();
        }

        /// The animator's moment into the matrices
        void Pose() {
            animator.Evaluate(pose);
            ComputeWorldMatrices(Data(), pose, world);
            palettes.resize(Data().skins.size());
            for (size_t i = 0; i < palettes.size(); ++i) {
                ComputeSkinPalette(Data().skins[i], {world.data(), world.size()}, palettes[i]);
            }
        }

        IntrusivePtr<ModelResource> resource;
        ModelAnimator animator;
        ModelPose pose;
        Vector<Mat4> world;
        Vector<Vector<Mat4>> palettes;
    };

    ModelPreview::ModelPreview(PoolString path) : _path(path) {
        _scene.ambient.intensity = kAmbientIntensity;
    }

    ModelPreview::ModelPreview(IntrusivePtr<ModelResource> model) : ModelPreview(PoolString()) {
        _given = std::move(model);
    }

    ModelPreview::~ModelPreview() {
        ReleaseModelOnGpu();
    }

    void ModelPreview::Reload() {
        ReleaseModelOnGpu();
        _model.reset();
        _isRead = false;
    }

    void ModelPreview::SetModel(IntrusivePtr<ModelResource> model) {
        Reload();
        _path = {};
        _given = std::move(model);
    }

    void ModelPreview::SetMaterial(IntrusivePtr<MaterialResource> material) {
        _scene.instances.clear();  // they borrow the one that is let go
        _material = std::move(material);
    }

    void ModelPreview::SetLights(const Lights3D& lights) {
        _scene.light = lights.light;
        _scene.light.shadow.reset();
        _scene.ambient = lights.ambient;
        _hasGivenLights = true;
    }

    ModelPreview::Model* ModelPreview::Read() {
        if (_isRead) {
            return _model.get();
        }
        _isRead = true;
        const IntrusivePtr<ModelResource> resource = _path.Empty() ? _given : CoreManager::GetResourceManager().Load<ModelResource>(_path.ToStringView()).GetPtr();
        if (!resource || resource->GetState() != ResourceState::Loaded) {
            return nullptr;
        }
        _model = MakeUnique<Model>(resource);

        // No clip plays yet, so this is the rest pose
        _model->Pose();
        const Optional<ModelBounds> box =
            ComputePosedBounds(_model->Data(), _model->resource->GetMeshBounds(), {_model->world.data(), _model->world.size()}, {_model->palettes.data(), _model->palettes.size()});
        _center = box ? (box->min + box->max) * 0.5f : Vec3{};
        _radius = box ? (box->max - box->min).Length() * 0.5f : 0.0f;
        if (!IsFinite(_center) || !(_radius > 0.0f) || !std::isfinite(_radius * kFarShare)) {
            _center = {};
            _radius = kFallbackRadius;
        }

        if (!_isRestChosen && !_model->Data().clips.empty()) {
            SelectClip(FindClip(_model->Data(), _clipName).value_or(0));
        }
        return _model.get();
    }

    const ModelData* ModelPreview::GetData() {
        const Model* const model = Read();
        return model != nullptr ? &model->Data() : nullptr;
    }

    void ModelPreview::SelectClip(Optional<uint32_t> clip) {
        Model* const model = Read();
        if (model == nullptr || (clip && *clip >= model->Data().clips.size())) {
            return;
        }
        _isRestChosen = !clip;
        if (clip) {
            _clipName = model->Data().clips[*clip].name;
            model->animator.Play(0, {.clip = *clip, .restart = true});
        } else {
            model->animator.Stop(0);
        }
        model->Pose();
    }

    Optional<uint32_t> ModelPreview::GetClip() const {
        return _model ? _model->animator.GetClip(0) : Optional<uint32_t>();
    }

    void ModelPreview::SetPlaying(bool playing) {
        _isPlaying = playing;
        if (const Optional<uint32_t> clip = GetClip(); playing && clip) {
            // Back to a loop after a seek: of the clip that plays already only the loop and the speed are taken
            _model->animator.Play(0, {.clip = *clip});
        }
    }

    void ModelPreview::Seek(float seconds) {
        const Optional<uint32_t> clip = GetClip();
        if (!clip) {
            return;
        }
        _isPlaying = false;
        // A looping time wraps its end to its start, so a seek is made on a one-shot
        _model->animator.Play(0, {.clip = *clip, .loop = false});
        _model->animator.SetTime(0, seconds);
        _model->Pose();
    }

    float ModelPreview::GetTime() const {
        return _model ? _model->animator.GetTime(0) : 0.0f;
    }

    void ModelPreview::Advance(float seconds) {
        if (!_isPlaying || !GetClip()) {
            return;
        }
        _model->animator.Advance(seconds);
        _model->Pose();
    }

    void ModelPreview::Turn(float yaw, float pitch) {
        _yaw = std::remainder(_yaw + yaw, 2.0f * std::numbers::pi_v<float>);
        _pitch = eastl::clamp(_pitch + pitch, -kMaxPitch, kMaxPitch);
    }

    void ModelPreview::SetView(float yaw, float pitch) {
        _yaw = 0.0f;
        _pitch = 0.0f;
        Turn(yaw, pitch);
    }

    Span<const Mat4> ModelPreview::GetNodeMatrices() const {
        if (!_model) {
            return {};
        }
        return {_model->world.data(), _model->world.size()};
    }

    void ModelPreview::PlaceCamera() {
        const float distance = _radius / std::sin(kFovY * 0.5f) * kFrameMargin;
        const float level = std::cos(_pitch);
        const Vec3 toEye{std::sin(_yaw) * level, std::sin(_pitch), std::cos(_yaw) * level};
        Camera3D& camera = _scene.camera;
        camera.target = _center;
        camera.position = _center + toEye * distance;
        camera.fovYRadians = kFovY;
        camera.nearPlane = distance * kNearShare;
        camera.farPlane = distance * kFarShare;
        if (_hasGivenLights) {
            return;
        }

        const Vec3 forward = toEye * -1.0f;
        const Vec3 side = Cross(forward, camera.up).Normalized();
        const Vec3 up = Cross(side, forward);
        _scene.light.direction = forward + side * kLightAside - up * kLightDown;
    }

    const Scene3D& ModelPreview::FillScene() {
        _scene.instances.clear();
        if (_model && _renderData) {
            _renderData->AppendInstances(_model->Data(), {_model->world.data(), _model->world.size()}, {_model->palettes.data(), _model->palettes.size()}, Mat4::Identity(), _scene.instances);
            if (_material) {
                OverrideModelMaterials(*_material, {_scene.instances.data(), _scene.instances.size()});
            }
        }
        PlaceCamera();
        return _scene;
    }

    const IRenderTarget* ModelPreview::Render(IRenderer& renderer) {
        if (renderer.GetId() != _rendererId) {
            ReleaseModelOnGpu();
            ReleaseTarget();
            _rendererId = renderer.GetId();
        }
        _problem = {};
        const Model* const model = Read();
        if (model == nullptr) {
            _problem = kNotLoaded;
            return nullptr;
        }
        if (!_isRenderDataAsked) {
            _isRenderDataAsked = true;
            if (std::expected<IntrusivePtr<ModelRenderData>, String> made = ModelRenderData::Create(renderer, model->Data())) {
                _renderData = std::move(*made);
            } else {
                _refusal = std::move(made.error());
            }
        }
        if (!_refusal.empty()) {
            _problem = _refusal;
            return nullptr;
        }
        // Renderer3D opens no pass for a scene without a mesh, so the target would be shown unwritten
        if (FillScene().instances.empty()) {
            _problem = kNoMesh;
            return nullptr;
        }
        if (!_isTargetAsked) {
            _isTargetAsked = true;
            _target = renderer.CreateRenderTarget(kSide, kSide);
        }
        if (!_target) {
            _problem = kNoTarget;
            return nullptr;
        }

        PassDesc pass;
        pass.target = _target.Get();
        pass.colorLoadOp = PassLoadOp::Clear;
        pass.clearColor = kBackground;
        pass.debugName = Names::pass;
        if (std::expected<void, String> drawn = _renderer3D.Render(renderer, _scene, pass); !drawn) {
            _refusal = std::move(drawn.error());
            _problem = _refusal;
            return nullptr;
        }
        return _target.Get();
    }

    void ModelPreview::ReleaseTarget() {
        _target.Reset();
        _isTargetAsked = false;
    }

    void ModelPreview::ReleaseModelOnGpu() {
        _scene.instances.clear();  // they hold the textures of their materials
        if (_renderData) {
            // A frame in flight may still draw from it
            const IntrusivePtr<IRenderer>& current = CoreManager::GetRenderer();
            if (current && current->GetId() == _rendererId) {
                current->WaitIdle();
            }
        }
        _renderData.Reset();
        _renderer3D.Reset();
        _problem = {};
        _refusal.clear();
        _isRenderDataAsked = false;
    }

}  // namespace BECore
