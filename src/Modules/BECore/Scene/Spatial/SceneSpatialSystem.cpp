#include "SceneSpatialSystem.h"

#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/EnvironmentTexture.h>
#include <BECore/Renderer/Render3D/LutTexture.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Renderer/Render3D/RenderQuality.h>
#include <BECore/Scene/Origin/OriginShift.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/Camera3DComponent.h>
#include <BECore/Scene/Spatial/DecalComponent.h>
#include <BECore/Scene/Spatial/DirectionalLightComponent.h>
#include <BECore/Scene/Spatial/EnvironmentComponent.h>
#include <BECore/Scene/Spatial/FrameCostSources.h>
#include <BECore/Scene/Spatial/LocalLightComponent.h>
#include <BECore/Scene/Spatial/MeshRendererComponent.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <BECore/Scene/Spatial/ModelScatterComponent.h>
#include <BECore/Scene/Spatial/ParticleEmitter3DComponent.h>
#include <BECore/Scene/Spatial/PointerTarget3DComponent.h>
#include <BECore/Scene/Spatial/SpatialBoxes.h>
#include <BECore/Scene/Spatial/SpatialWorld.h>
#include <BECore/Scene/Spatial/WindComponent.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <Events/ApplicationEvents.h>

namespace BECore {

    namespace {

        // The parts of a mesh renderer in its motion ids
        constexpr uint32_t kBodyPart = 0;
        constexpr uint32_t kFacePart = 1;

        struct Names {
            static constexpr auto pass = "Scene3D"_intern;
            static constexpr auto mesh = "SpatialMesh"_intern;
        };

        template <typename T>
        const T* FindShown(const Vector<const T*>& components) {
            const auto found = std::find_if(components.begin(), components.end(), [](const T* component) { return SceneSpatialSystem::IsShown(*component); });
            return found != components.end() ? *found : nullptr;
        }

        template <typename T>
        void RemoveFrom(Vector<T*>& components, const std::type_identity_t<T>& component) {
            components.erase(std::remove(components.begin(), components.end(), &component), components.end());
        }

        /// True for a node whose shapes stand for what it draws: it has a mesh or model renderer that is enabled
        bool HasRenderer(const SceneNode& node) {
            const auto& components = node.GetComponents();
            return std::any_of(components.begin(), components.end(),
                               [](const IntrusivePtr<IComponent>& component) { return component->IsEnabled() && (component->Is<MeshRendererComponent>() || component->Is<ModelRendererComponent>()); });
        }

        /// Puts the focus on the node `dofFocusNode` of @p camera names, at the depth of its place along the view of @p eye. What the camera's field
        /// asked for stays with no such node, and with one that is not in front of the eye
        void FollowFocus(const Camera3DComponent& camera, const Camera3D& eye, DepthOfFieldSettings& settings) {
            if (camera._dofFocusNode.IsEmpty()) {
                return;
            }
            const SceneNode* const focus = camera._dofFocusNode.Get(camera.GetNode());
            if (focus == nullptr) {
                return;
            }
            const float depth = Dot(GetSpatialWorld(*focus).TransformPoint({}) - eye.position, (eye.target - eye.position).Normalized());
            if (depth > 0.0f) {
                settings.focusDistance = depth;
            }
        }

        // Pixels of one model are up to 256 MB, and one is uploaded a frame: more would be held than will soon be drawn
        constexpr ptrdiff_t kMaxDecodes = 2;

        BoxMeshData BuildMeshData(const SpatialMeshKey& key) {
            switch (key.shape) {
                case MeshShape::Plane:
                    return {MakePlane({key.size.x, key.size.z}), {}};
                case MeshShape::RoundedBox:
                    return MakeRoundedBox(key.size, key.radius, key.segments);
                case MeshShape::Sphere:
                    return {MakeEllipsoid(key.size, key.segments), {}};
                default:
                    return MakeBox(key.size);
            }
        }

    }  // namespace

    SceneSpatialSystem::SceneSpatialSystem(Scene& scene) : _scene(scene) {
        // Subscribed after the renderer's own handler, so it runs before the renderer destroys its device
        Subscribe<ApplicationEvents::ApplicationCleanUpEvent, &SceneSpatialSystem::OnApplicationCleanUp>(this);
        Subscribe<RenderEvents::DeviceResetEvent, &SceneSpatialSystem::OnDeviceReset>(this);
        Subscribe<ModelEvents::ModelReloadedEvent, &SceneSpatialSystem::OnModelReloaded>(this);
    }

    SceneSpatialSystem::~SceneSpatialSystem() {
        Release();
    }

    void SceneSpatialSystem::Draw() {
        const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer();
        if (!renderer || renderer->GetOutputWidth() < 1.0f || renderer->GetOutputHeight() < 1.0f) {
            return;
        }
        BE_PROFILE_SCOPE("SceneSpatialSystem::Draw");
        if (!Fill(*renderer)) {
            return;
        }
        // A tool's own picture takes no costs meant for the next picture of the scene and asks for no frame
        const bool isShot = _scene.GetShotOverride().eye.has_value();
        if (!isShot) {
            _renderer3D.RequestFrameCosts(std::move(_frameCosts));
        }
        PassDesc pass;
        pass.colorLoadOp = PassLoadOp::Load;  // over what the frame starts with
        pass.debugName = Names::pass;
        _rendered = true;
        if (const std::expected<void, String> drawn = _renderer3D.Render(*renderer, _scene3D, pass); !drawn) {
            Report(drawn.error());
            return;
        }
        if (!isShot) {
            KeepRefining();
        }
    }

    void SceneSpatialSystem::KeepRefining() {
        const uint64_t frame = CoreManager::GetTime().GetFrameCount();
        // A moment drawn again refines nothing, so a paused app is not kept running
        if (_renderer3D.NeedsTemporalFrames() && frame != _drawnFrame) {
            CoreManager::GetFrameDemand().Need(AnimationFrameClass::FiniteEffect);
        }
        _drawnFrame = frame;
    }

    void SceneSpatialSystem::OnOriginShift(const OriginShift& shift) {
        _targetPick.reset();
        _renderer3D.ShiftOrigin(shift.offset);
    }

    bool SceneSpatialSystem::IsShown(const IComponent& component) {
        if (!component.IsEnabled()) {
            return false;
        }
        for (const SceneNode* node = component.TryGetNode(); node != nullptr; node = node->GetParent()) {
            if (!node->IsDrawn() || node->HasEditorFlag(EditorFlags::Hidden)) {
                return false;
            }
        }
        return true;
    }

    bool SceneSpatialSystem::ShowsDrawable() const {
        const auto isShown = [](const IComponent* component) { return IsShown(*component); };
        return std::any_of(_renderers.begin(), _renderers.end(), isShown) || std::any_of(_emitters.begin(), _emitters.end(), isShown) || _scatter.ShowsDrawable() || _terrainSets.ShowsDrawable() ||
               std::any_of(_modelRenderers.begin(), _modelRenderers.end(), [](const ModelRendererComponent* component) { return component->GetModel() && IsShown(*component); });
    }

    Optional<Camera3D> SceneSpatialSystem::FindViewCamera() const {
        const Camera3DComponent* const camera = FindShown(_cameras);
        return camera != nullptr ? Optional<Camera3D>(camera->MakeCamera()) : Optional<Camera3D>();
    }

    void SceneSpatialSystem::TakeRenderer(IRenderer& renderer) {
        if (renderer.GetId() != _rendererId) {
            Release();
            _rendererId = renderer.GetId();
            _reported.clear();
            _reportedNoDevice = false;
        }
    }

    bool SceneSpatialSystem::PrepareModel(const IntrusivePtr<ModelResource>& resource, IntrusivePtr<ModelPreparation>& preparation) {
        const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer();
        if (_cleanedUp || !resource || !renderer || renderer->GetGpuDevice() == nullptr) {
            return true;
        }
        const ImageDecodeFunction decode = renderer->GetPoolImageDecoder();
        if (decode == nullptr) {
            return true;
        }
        TakeRenderer(*renderer);
        DropGivenUpPreparations();
        if (!preparation || preparation->_resource != resource) {
            const auto found = std::find_if(_preparations.begin(), _preparations.end(), [&resource](const IntrusivePtr<ModelPreparation>& other) { return other->_resource == resource; });
            if (found != _preparations.end()) {
                preparation = *found;
            } else {
                preparation = New<ModelPreparation>(PassKey<SceneSpatialSystem>{}, resource);
                _preparations.push_back(preparation);
            }
        }
        UploadPrepared(*renderer);
        if (FindModel(*resource) != nullptr) {
            preparation->_decode.Reset();  // a draw may have made the model before its images were taken
            return true;
        }
        if (!preparation->_decode) {
            const auto decodes = std::count_if(_preparations.begin(), _preparations.end(), [](const IntrusivePtr<ModelPreparation>& other) { return static_cast<bool>(other->_decode); });
            if (decodes < kMaxDecodes) {
                const Vector<ModelImage>& images = resource->GetData().images;
                preparation->_decode = ModelImageDecode::Start({images.data(), images.size()}, decode);
            }
        }
        return false;
    }

    void SceneSpatialSystem::GiveUp(IntrusivePtr<ModelPreparation>& preparation) {
        if (!preparation) {
            return;
        }
        const IntrusivePtr<ModelResource> resource = preparation->_resource;
        preparation.Reset();
        DropGivenUpPreparations();
        const bool isWanted = std::any_of(_preparations.begin(), _preparations.end(), [&resource](const IntrusivePtr<ModelPreparation>& other) { return other->_resource == resource; }) ||
                              std::any_of(_modelRenderers.begin(), _modelRenderers.end(), [&resource](const ModelRendererComponent* component) { return component->GetModel() == resource; });
        SharedModel* const shared = FindModel(*resource);
        // One that was drawn goes by DropUnused()
        if (isWanted || shared == nullptr || shared->lastFill != 0) {
            return;
        }
        if (const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer()) {
            renderer->WaitIdle();  // its upload may still be on the way
        }
        _models.erase(resource.Get());
    }

    void SceneSpatialSystem::DropGivenUpPreparations() {
        _preparations.erase(std::remove_if(_preparations.begin(), _preparations.end(), [](const IntrusivePtr<ModelPreparation>& preparation) { return preparation->GetRefCount() == 1; }),
                            _preparations.end());
    }

    void SceneSpatialSystem::UploadPrepared(IRenderer& renderer) {
        const uint64_t frame = CoreManager::GetTime().GetFrameCount();
        if (_uploadFrame == frame) {
            return;
        }
        for (const IntrusivePtr<ModelPreparation>& preparation : _preparations) {
            if (!preparation->_decode || !preparation->_decode->IsDone()) {
                continue;
            }
            ModelPixels pixels = preparation->_decode->Take();
            preparation->_decode.Reset();
            if (FindModel(*preparation->_resource) == nullptr) {
                MakeModel(renderer, preparation->_resource, std::move(pixels));
                _uploadFrame = frame;
                return;
            }
        }
    }

    bool SceneSpatialSystem::Fill(IRenderer& renderer) {
        if (_cleanedUp) {
            return false;
        }
        TakeRenderer(renderer);
        _scene3D.instances.clear();
        _scene3D.instanceSets.clear();
        _scene3D.localLights.clear();
        _scene3D.billboardGroups.clear();
        _scene3D.decals.clear();
        ++_fillCount;
        if (_frameCosts && _frameCosts->GetRefCount() == 1) {
            _frameCosts = {};
        }
        const Optional<Camera3D>& eye = _scene.GetShotOverride().eye;
        FrameCosts* const costs = eye ? nullptr : _frameCosts.Get();
        if (costs != nullptr) {
            costs->Restart();
        }

        const Camera3DComponent* const camera = FindShown(_cameras);
        FillTemporal(camera);
        FillCamera(renderer, camera);
        IGpuDevice* device = nullptr;
        bool deviceAsked = false;
        // What a shown component is drawn on; null when nothing can be. Asked for only once there is something to draw
        const bool hasEye = camera != nullptr || eye.has_value();
        const auto findDrawDevice = [this, &renderer, hasEye, &device, &deviceAsked]() -> IGpuDevice* {
            if (!hasEye) {
                if (!_warnedNoCamera) {
                    _warnedNoCamera = true;
                    LOG_WARNING("Scene '{}': it has 3D meshes, models or particles and no Camera3DComponent that is enabled and visible, so nothing 3D is drawn", _scene.GetName().ToStringView());
                }
                return nullptr;
            }
            if (!deviceAsked) {
                deviceAsked = true;
                device = FindDevice(renderer);
            }
            return device;
        };
        FillMeshRenderers(findDrawDevice, costs);
        const uint32_t levelSkip = CoreManager::GetRenderQuality().GetLimits()._modelLodSkip;
        FillModelRenderers(renderer, findDrawDevice, costs, levelSkip);
        for (ParticleEmitter3DComponent* component : _emitters) {
            if (component->GetLiveCount() != 0 && IsShown(*component) && findDrawDevice() != nullptr) {
                _scene3D.billboardGroups.push_back(component->BuildGroup({}));
            }
        }
        const auto takeModel = [this, &renderer](const IntrusivePtr<ModelResource>& resource, bool make) -> const ModelRenderData* {
            SharedModel* shared = FindModel(*resource);
            if (shared == nullptr && make) {
                shared = &MakeModel(renderer, resource);
            }
            if (shared == nullptr) {
                return nullptr;
            }
            shared->lastFill = _fillCount;
            return shared->data.Get();
        };
        const auto report = [this](const String& reason) { Report(reason); };
        _scatter.Fill(renderer, findDrawDevice, takeModel, report, _scene3D.instanceSets, costs, levelSkip);
        if (_terrainSets.Fill(_scene3D.camera.position, findDrawDevice, report, _scene3D.instances, FindGroundWaitFrame(), costs)) {
            CoreManager::GetFrameDemand().Need(AnimationFrameClass::FiniteEffect);
        }
        DropUnused(renderer);
        if (_scene3D.instances.empty() && _scene3D.instanceSets.empty() && _scene3D.billboardGroups.empty()) {
            return false;
        }

        FillLightsAndSurroundings(renderer);
        // No component names a scale or a detiling form, and the scene is reused: without this a raised level would keep the lower ones
        _scene3D.renderScale = 1.0f;
        _scene3D.fullTerrainDetiling = true;
        // Last, on the filled picture alone: the components keep what they ask for, so a higher level shows it again at the next fill
        ApplyRenderQuality(CoreManager::GetRenderQuality().GetLimits(), _scene3D);
        return true;
    }

    Optional<uint64_t> SceneSpatialSystem::FindGroundWaitFrame() const {
        if (CoreManager::GetControlService().IsManualClock() || CoreManager::GetPlaySession().IsEditing() || _scene.GetShotOverride().eye) {
            return {};
        }
        return CoreManager::GetTime().GetFrameCount();
    }

    void SceneSpatialSystem::FillCamera(IRenderer& renderer, const Camera3DComponent* camera) {
        const Optional<Camera3D>& eye = _scene.GetShotOverride().eye;
        if (camera != nullptr) {
            _scene3D.camera = camera->MakeCamera();
            _scene3D.post = camera->MakePostSettings();
            _scene3D.post.view = _view;
            _scene3D.post.ldr.grade.lut = FindLut(renderer, camera->_lutTexture);
            if (!eye) {
                FollowFocus(*camera, _scene3D.camera, _scene3D.post.depthOfField);
            }
            _scene3D.anisotropy = camera->_anisotropy;
            _scene3D.ambientOcclusion = camera->MakeAmbientOcclusionSettings();
            _scene3D.screenReflections = camera->MakeScreenReflectionSettings();
        } else if (eye) {
            const Scene3D defaults;  // the scene of the pass is reused and may hold the steps of a camera that left
            _scene3D.post = defaults.post;
            _scene3D.post.view = _view;
            _scene3D.anisotropy = defaults.anisotropy;
            _scene3D.ambientOcclusion = defaults.ambientOcclusion;
            _scene3D.screenReflections = defaults.screenReflections;
        }
        if (eye) {
            _scene3D.camera = *eye;
            _scene3D.post.depthOfField = {};  // its focus is that of the camera of the scene
        }
    }

    void SceneSpatialSystem::FillMeshRenderers(ScatterSets::FindDevice findDrawDevice, FrameCosts* costs) {
        for (const MeshRendererComponent* component : _renderers) {
            const SpatialMeshKey key = component->GetMeshKey();
            SharedMesh* shared = FindMesh(key);
            if (shared != nullptr) {
                shared->lastFill = _fillCount;  // a hidden one keeps its mesh for when it shows again
            }
            if (!IsShown(*component)) {
                continue;
            }
            IGpuDevice* const drawOn = findDrawDevice();
            if (drawOn == nullptr) {
                continue;
            }
            if (shared == nullptr) {
                shared = &MakeMesh(*drawOn, key);
            }
            const Mat4 model = GetSpatialWorld(component->GetNode());
            const size_t first = _scene3D.instances.size();
            if (shared->body) {
                _scene3D.instances.push_back({shared->body.Get(), component->MakeBodyMaterial(), model});
                _scene3D.instances.back().motionId = MakeMotionId(component->GetMotionOwner(), kBodyPart);
                _scene3D.instances.back().receiveDecals = component->_receiveDecals;
            }
            if (shared->face) {
                _scene3D.instances.push_back({shared->face.Get(), component->MakeFaceMaterial(), model});
                _scene3D.instances.back().motionId = MakeMotionId(component->GetMotionOwner(), kFacePart);
                _scene3D.instances.back().receiveDecals = component->_receiveDecals;
            }
            if (costs != nullptr) {
                const uint32_t source = costs->FindOrAddSource(component, MakeFrameCostSource(FrameCostKind::Mesh, *component));
                costs->NameInstances(first, _scene3D.instances.size() - first, source);
            }
        }
    }

    void SceneSpatialSystem::FillModelRenderers(IRenderer& renderer, ScatterSets::FindDevice findDrawDevice, FrameCosts* costs, uint32_t levelSkip) {
        for (const ModelRendererComponent* component : _modelRenderers) {
            const IntrusivePtr<ModelResource>& resource = component->GetModel();
            if (!resource) {
                continue;
            }
            SharedModel* shared = FindModel(*resource);
            if (shared != nullptr) {
                shared->lastFill = _fillCount;  // as a mesh: a hidden one keeps it
            }
            if (!IsShown(*component) || findDrawDevice() == nullptr) {
                continue;
            }
            if (shared == nullptr) {
                shared = &MakeModel(renderer, resource);
            }
            if (shared->data) {
                const size_t first = _scene3D.instances.size();
                shared->data->AppendInstances(resource->GetData(), component->GetNodeMatrices(), component->GetSkinPalettes(), GetSpatialWorld(component->GetNode()), _scene3D.instances,
                                              &_scene3D.camera, component->_exactBounds, component->GetMotionOwner(), levelSkip);
                const Span<MeshInstance> appended{_scene3D.instances.data() + first, _scene3D.instances.size() - first};
                component->OverrideMaterials(appended);
                for (MeshInstance& instance : appended) {
                    instance.receiveDecals = component->_receiveDecals;
                }
                if (costs != nullptr) {
                    // The renderers of one file are one row, named by the file and standing at the first of them
                    FrameCostSource source = MakeFrameCostSource(FrameCostKind::Model, *component);
                    source.name = String(resource->GetPath().ToStringView());
                    source.model = resource->GetPath();
                    source.levels = CountLodLevels(resource->GetData());
                    costs->NameInstances(first, appended.size(), costs->FindOrAddSource(nullptr, std::move(source)));
                }
            }
        }
    }

    void SceneSpatialSystem::FillLightsAndSurroundings(IRenderer& renderer) {
        const Lights3D lights = FindLights();
        _scene3D.light = lights.light;
        if (_scene3D.light.shadow) {
            _scene3D.light.shadow->origin = _scene.GetOrigin();
        }
        _scene3D.ambient = lights.ambient;
        for (const LocalLightComponent* component : _localLights) {
            if (IsShown(*component)) {
                _scene3D.localLights.push_back(component->MakeLight());
            }
        }
        const EnvironmentComponent* const environment = FindShown(_environments);
        _scene3D.fog = environment != nullptr ? environment->MakeFog() : Fog3D{};
        FillEnvironment(renderer, environment);
        FillWind(FindShown(_winds));
        for (const DecalComponent* component : _decals) {
            if (!IsShown(*component)) {
                continue;
            }
            if (Optional<Decal> decal = component->MakeDecal()) {
                _scene3D.decals.push_back(std::move(*decal));
            }
        }
    }

    void SceneSpatialSystem::FillTemporal(const Camera3DComponent* camera) {
        const uint32_t cuts = camera != nullptr ? camera->GetHistoryCuts() : 0;
        // The picture through a shot's eye is no neighbour of the ones before and after it
        const bool isShot = _scene.GetShotOverride().eye.has_value();
        if (camera != _viewCamera || cuts != _viewCameraCuts || isShot || _lastFillWasShot) {
            _lastFillWasShot = isShot;
            _viewCamera = camera;
            _viewCameraCuts = cuts;
            ++_cut;
        }
        const Time& time = CoreManager::GetTime();
        const double total = time.GetTotalTime();
        // Seconds as the screen sees them, so that a slowed game blurs little, as a camera would. Summed from the growth, since the scale changes on
        // the way; a game time that was set back only stops this clock
        if (_totalTime) {
            _seconds += std::max(total - *_totalTime, 0.0) / time.GetTimeScale();
        }
        _totalTime = total;
        // The game frame, which stands in a pause: a held picture is drawn the same however often
        _scene3D.temporal = {time.GetFrameCount(), _cut, _seconds};
    }

    Lights3D SceneSpatialSystem::FindLights() const {
        const DirectionalLightComponent* const light = FindShown(_lights);
        return light != nullptr ? Lights3D{light->MakeLight(), light->MakeAmbient()} : Lights3D{};
    }

    Optional<SpatialHit> SceneSpatialSystem::PickAt(const Vec2& outputPoint, SpatialPickKind kind) const {
        const Vec2 output = _scene.GetDrawOutputSize();
        const Optional<Camera3D> eye = FindViewCamera();
        if (!eye || !(output.x > 0.0f && output.y > 0.0f)) {
            return std::nullopt;
        }
        if (!(outputPoint.x >= 0.0f && outputPoint.y >= 0.0f && outputPoint.x <= output.x && outputPoint.y <= output.y)) {
            return std::nullopt;
        }
        const Vec2 ndc{2.0f * outputPoint.x / output.x - 1.0f, 1.0f - 2.0f * outputPoint.y / output.y};
        const Ray3 ray = eye->MakeRay(ndc, output.x / output.y);

        Optional<SpatialHit> nearest;
        const auto offer = [&eye](Optional<SpatialHit>& best, const IComponent& component, float depth) {
            // Only what lies between the planes is drawn; of two at one depth the first stays, as it does in the depth test
            if (depth >= eye->nearPlane && depth <= eye->farPlane && (!best || depth < best->depth)) {
                best = SpatialHit{&component, depth};
            }
        };
        const IComponent* tested = nullptr;
        const auto take = [&ray, &nearest, &tested, &offer](const SpatialBox& box) {
            if (const Optional<float> depth = EnterSpatialBox(box, ray)) {
                offer(nearest, *tested, *depth);
            }
        };
        /// True where a solid shape of the node stands for @p component, which is then met there and not at its boxes
        const auto takeShape = [this, &ray, &eye, &nearest, &offer](const IComponent& component) {
            const NodeShape shape = FindSolidShape(component.GetNode(), ray, eye->farPlane);
            if (shape.enter) {
                offer(nearest, component, *shape.enter);
            }
            return shape.isSolid;
        };
        for (const MeshRendererComponent* component : _renderers) {
            if (IsShown(*component) && !takeShape(*component)) {
                tested = component;
                VisitSpatialBoxes(*component, take);
            }
        }
        for (const ModelRendererComponent* component : _modelRenderers) {
            if (!IsShown(*component) || takeShape(*component)) {
                continue;
            }
            const Optional<ModelBounds>& around = component->GetPoseBounds();
            // One box around the model first: a model has a box per joint to test
            if (!around || !EnterSpatialBox({GetSpatialWorld(component->GetNode()), (around->min + around->max) * 0.5f, (around->max - around->min) * 0.5f}, ray)) {
                continue;
            }
            tested = component;
            VisitSpatialBoxes(*component, take);
        }

        // The shapes of the nodes that draw nothing
        Optional<SpatialHit> sensor;
        const auto offerBare = [this, &ray, &eye, &offer](const IComponent& component, Optional<SpatialHit>& solidInto, Optional<SpatialHit>& sensorInto) {
            if (!IsShown(component) || HasRenderer(component.GetNode())) {
                return;
            }
            const Optional<ScenePickShape> shape = _scene.FindPickShape(component, ray, eye->farPlane);
            if (shape && shape->enter) {
                offer(shape->isSensor ? sensorInto : solidInto, component, *shape->enter);
            }
        };
        if (kind == SpatialPickKind::Editor) {
            _scene.VisitPickShapes([&offerBare, &nearest, &sensor](const IComponent& component) { offerBare(component, nearest, sensor); });
            // A sensor is taken only where nothing else is
            return nearest ? nearest : sensor;
        }
        // A player is stopped only by what was made to be clicked: the shapes of a node with its own target, a sensor's like any other
        for (const PointerTarget3DComponent* target : _targets) {
            if (!IsShown(*target)) {
                continue;
            }
            for (const IntrusivePtr<IComponent>& component : target->GetNode().GetComponents()) {
                offerBare(*component, nearest, nearest);
            }
        }
        return nearest;
    }

    SceneSpatialSystem::NodeShape SceneSpatialSystem::FindSolidShape(const SceneNode& node, const Ray3& ray, float reach) const {
        NodeShape found;
        for (const IntrusivePtr<IComponent>& component : node.GetComponents()) {
            if (!component->IsEnabled()) {
                continue;
            }
            const Optional<ScenePickShape> shape = _scene.FindPickShape(*component, ray, reach);
            if (!shape || shape->isSensor) {
                continue;
            }
            found.isSolid = true;
            if (shape->enter && (!found.enter || *shape->enter < *found.enter)) {
                found.enter = shape->enter;
            }
        }
        return found;
    }

    const PointerTarget3DComponent* SceneSpatialSystem::FindTargetAt(const Vec2& outputPoint) {
        const Optional<uint64_t> dispatch = CoreManager::GetUIInput().GetDispatchSerial();
        if (dispatch && _targetPick && _targetPick->dispatch == *dispatch && _targetPick->point == outputPoint) {
            return _targetPick->target;
        }
        const Optional<SpatialHit> hit = PickAt(outputPoint);
        const PointerTarget3DComponent* const target = hit ? FindTargetOf(*hit->component) : nullptr;
        if (dispatch) {
            _targetPick = TargetPick{*dispatch, outputPoint, target};
        }
        return target;
    }

    const PointerTarget3DComponent* SceneSpatialSystem::FindTargetOf(const IComponent& drawn) const {
        for (const SceneNode* node = &drawn.GetNode(); node != nullptr; node = node->GetParent()) {
            const auto found = std::find_if(_targets.begin(), _targets.end(), [node](const PointerTarget3DComponent* target) { return target->IsEnabled() && target->TryGetNode() == node; });
            if (found != _targets.end()) {
                return *found;
            }
        }
        return nullptr;
    }

    SceneSpatialSystem::SharedMesh* SceneSpatialSystem::FindMesh(const SpatialMeshKey& key) {
        const auto found = _meshes.find(key);
        return found != _meshes.end() ? &found->second : nullptr;
    }

    SceneSpatialSystem::SharedMesh& SceneSpatialSystem::MakeMesh(IGpuDevice& device, const SpatialMeshKey& key) {
        const BoxMeshData data = BuildMeshData(key);
        SharedMesh shared;
        shared.lastFill = _fillCount;
        shared.body = Mesh::Create(device, data.body, Names::mesh);
        shared.face = Mesh::Create(device, data.face, Names::mesh);
        // Kept even so, or it would be tried at every draw
        if ((!shared.body && !data.body.indices.empty()) || (!shared.face && !data.face.indices.empty())) {
            Report(String("the renderer did not make the mesh of a shape"));
        }
        return _meshes.emplace(key, std::move(shared)).first->second;
    }

    SceneSpatialSystem::SharedModel* SceneSpatialSystem::FindModel(const ModelResource& resource) {
        const auto found = _models.find(&resource);
        return found != _models.end() ? &found->second : nullptr;
    }

    SceneSpatialSystem::SharedModel& SceneSpatialSystem::MakeModel(IRenderer& renderer, const IntrusivePtr<ModelResource>& resource, Optional<ModelPixels> ahead) {
        SharedModel shared;
        shared.resource = resource;
        shared.lastFill = ahead ? 0 : _fillCount;  // 0, which no Fill() has: no draw has asked for it yet
        // Kept when refused too, or it would be tried, and its images decoded, at every draw
        std::expected<IntrusivePtr<ModelRenderData>, String> made =
            ahead ? ModelRenderData::Create(renderer, resource->GetData(), std::move(*ahead)) : ModelRenderData::Create(renderer, resource->GetData());
        if (made) {
            shared.data = std::move(*made);
        } else {
            Report(Format("the model '{}': {}", resource->GetPath().ToStringView(), made.error()));
        }
        return _models.emplace(resource.Get(), std::move(shared)).first->second;
    }

    IGpuDevice* SceneSpatialSystem::FindDevice(IRenderer& renderer) {
        IGpuDevice* const device = renderer.GetGpuDevice();
        // The reason is a new string, so it is not asked for at every draw of a renderer without 3D
        if (device == nullptr && !_reportedNoDevice) {
            _reportedNoDevice = true;
            LogNoGpuDevice(Format("Scene '{}'", _scene.GetName().ToStringView()), renderer);
        }
        return device;
    }

    void SceneSpatialSystem::DropUnused(IRenderer& renderer) {
        DropGivenUpPreparations();
        const auto isUnused = [this](const auto& entry) { return entry.second.lastFill != _fillCount; };
        // A model that is being prepared has no component yet
        const auto isUnusedModel = [this, &isUnused](const auto& entry) {
            return isUnused(entry) &&
                   std::none_of(_preparations.begin(), _preparations.end(), [&entry](const IntrusivePtr<ModelPreparation>& preparation) { return preparation->_resource == entry.second.resource; });
        };
        // Not std::, which with libstdc++ does not compile over the iterators of an EASTL hash map
        if (eastl::none_of(_meshes.begin(), _meshes.end(), isUnused) && eastl::none_of(_models.begin(), _models.end(), isUnusedModel)) {
            return;
        }
        renderer.WaitIdle();  // a frame in flight may still draw from them
        eastl::erase_if(_meshes, isUnused);
        eastl::erase_if(_models, isUnusedModel);
    }

    void SceneSpatialSystem::Report(const String& reason) {
        if (std::find(_reported.begin(), _reported.end(), reason) != _reported.end()) {
            return;
        }
        _reported.push_back(reason);
        LOG_ERROR("Scene '{}': cannot draw in 3D: {}", _scene.GetName().ToStringView(), reason);
    }

    IntrusivePtr<ITexture> SceneSpatialSystem::FindLut(IRenderer& renderer, PoolString path) {
        // A renderer with no GPU device draws nothing in 3D (FindDevice() says so once), so a table is neither decoded nor reported for it
        if (renderer.GetGpuDevice() == nullptr) {
            return {};
        }
        if (path == _lutPath) {
            return _lut;
        }
        if (_lut) {
            renderer.WaitIdle();  // the frame in flight may still read the table the chain holds
            _lut = {};
        }
        _lutPath = path;
        if (path.Empty()) {
            return {};
        }
        std::expected<IntrusivePtr<ITexture>, String> loaded = LoadLutTexture(renderer, path);
        if (!loaded) {
            Report(Format("{}; the camera draws without colour grading", loaded.error()));
            return {};
        }
        _lut = std::move(*loaded);
        return _lut;
    }

    void SceneSpatialSystem::FillEnvironment(IRenderer& renderer, const EnvironmentComponent* component) {
        // As FindLut(): a renderer with no GPU device draws nothing in 3D, so the file is neither read nor reported for it
        if (renderer.GetGpuDevice() == nullptr) {
            _scene3D.environment.reset();
            return;
        }
        // With none shown the loaded one stays, so that a node hidden for a while does not read the file again
        if (component == nullptr) {
            _scene3D.environment.reset();
            return;
        }
        const PoolString path = component->_environment;
        const PoolString blendPath = component->_blendEnvironment;
        if (path != _environmentPath || blendPath != _blendEnvironmentPath) {
            if (_environment) {
                renderer.WaitIdle();  // the frame in flight may still read the maps
                _environment.reset();
            }
            _environmentPath = path;
            _blendEnvironmentPath = blendPath;
            if (!path.Empty()) {
                LoadEnvironment(renderer);
            }
        }
        if (_environment) {
            _environment->intensity = component->_intensity;
            _environment->yawRadians = component->GetYawRadians();
            _environment->showSky = component->_showSky;
            _environment->skyIntensity = component->_skyIntensity;
            if (_environment->blend) {
                _environment->blend->weight = component->_blendWeight;
            }
        }
        _scene3D.environment = _environment;
    }

    void SceneSpatialSystem::LoadEnvironment(IRenderer& renderer) {
        String pairRefusal;
        if (!_blendEnvironmentPath.Empty()) {
            std::expected<Environment3D, String> pair = LoadEnvironmentPairTexture(renderer, _environmentPath, _blendEnvironmentPath);
            if (pair) {
                _environment = std::move(*pair);
                return;
            }
            pairRefusal = std::move(pair.error());
        }
        std::expected<Environment3D, String> single = LoadEnvironmentTexture(renderer, _environmentPath);
        // One report: when the first sky fails too, its own reason is the one that matters
        if (!single) {
            Report(Format("{}; the scene draws with the flat ambient", single.error()));
            return;
        }
        _environment = std::move(*single);
        if (!pairRefusal.empty()) {
            Report(Format("{}; the scene draws with the first sky alone", pairRefusal));
        }
    }

    void SceneSpatialSystem::FillWind(const WindComponent* component) {
        if (component == nullptr) {
            _scene3D.wind = {};
            _windClock.Reset();
            return;
        }
        const bool moves = component->_strength > 0.0f && std::any_of(_scene3D.instanceSets.begin(), _scene3D.instanceSets.end(), HasSway);
        const double now = CoreManager::GetTime().GetTotalTime();
        // The app's time goes on while the scenes are edited, and an edited scene stands
        const bool editing = CoreManager::GetPlaySession().IsEditing();
        _scene3D.wind = component->MakeWind(editing ? _windClock.Stand(now) : _windClock.Advance(now, moves, CoreManager::GetFrameDemand()));
        _scene3D.wind.origin = _scene.GetOrigin();
    }

    void SceneSpatialSystem::Release() {
        _scene3D.instances.clear();  // they hold the textures of their materials
        _scene3D.decals.clear();
        _scene3D.instanceSets.clear();
        _scene3D.billboardGroups.clear();
        _scene3D.post.ldr.grade.lut = {};
        _scene3D.environment.reset();
        _lut = {};
        _lutPath = {};
        _environment.reset();
        _environmentPath = {};
        _blendEnvironmentPath = {};
        // A flat picture of _scatter comes with a model of _models, so there is nothing a frame may still draw when these are empty
        const bool isHeld = !_meshes.empty() || !_models.empty() || _terrainSets.HoldsMeshes() || _rendered;
        if (isHeld) {
            if (const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer()) {
                renderer->WaitIdle();
            }
        }
        _scatter.Release();
        _terrainSets.Release();
        if (!isHeld) {
            return;
        }
        _meshes.clear();
        _models.clear();
        _renderer3D.Reset();
        _rendered = false;
    }

    void SceneSpatialSystem::OnDeviceReset(const RenderEvents::DeviceResetEvent& event) {
        // The pictures of the render targets alone touch nothing of this system; a whole device took its buffers and textures, which the
        // next Draw() makes again
        if (!event.targetsOnly) {
            Release();
        }
    }

    void SceneSpatialSystem::OnModelReloaded(const ModelEvents::ModelReloadedEvent& event) {
        for (const ModelRendererComponent* component : _modelRenderers) {
            if (component->_model == event.path) {
                // It registered itself, so it is not a const object
                const_cast<ModelRendererComponent*>(component)->ReloadModel();
            }
        }
        _scatter.OnModelReloaded(event.path);
    }

    void SceneSpatialSystem::OnApplicationCleanUp() {
        Release();
        _cleanedUp = true;
    }

    uint32_t SceneSpatialSystem::AddRenderer(const MeshRendererComponent& component, PassKey<MeshRendererComponent>) {
        _renderers.push_back(&component);
        _targetPick.reset();
        return ++_motionOwners;
    }

    void SceneSpatialSystem::RemoveRenderer(const MeshRendererComponent& component, PassKey<MeshRendererComponent>) {
        RemoveFrom(_renderers, component);
        _scene3D.instances.clear();
        _targetPick.reset();
    }

    uint32_t SceneSpatialSystem::AddModel(const ModelRendererComponent& component, PassKey<ModelRendererComponent>) {
        _modelRenderers.push_back(&component);
        _targetPick.reset();
        return ++_motionOwners;
    }

    void SceneSpatialSystem::RemoveModel(const ModelRendererComponent& component, PassKey<ModelRendererComponent>) {
        RemoveFrom(_modelRenderers, component);
        _scene3D.instances.clear();
        _targetPick.reset();
    }

    void SceneSpatialSystem::OnModelChanged(PassKey<ModelRendererComponent>) {
        _scene3D.instances.clear();
        _targetPick.reset();
    }

    void SceneSpatialSystem::OnMaterialChanged(PassKey<MeshRendererComponent>) {
        _scene3D.instances.clear();
    }

    void SceneSpatialSystem::AddDecal(const DecalComponent& component, PassKey<DecalComponent>) {
        _decals.push_back(&component);
    }

    void SceneSpatialSystem::RemoveDecal(const DecalComponent& component, PassKey<DecalComponent>) {
        RemoveFrom(_decals, component);
        _scene3D.decals.clear();
    }

    void SceneSpatialSystem::OnDecalMaterialChanged(PassKey<DecalComponent>) {
        _scene3D.decals.clear();
    }

    void SceneSpatialSystem::AddScatter(const ModelScatterComponent& component, PassKey<ModelScatterComponent>) {
        _scatter.Add(component);
    }

    void SceneSpatialSystem::RemoveScatter(const ModelScatterComponent& component, PassKey<ModelScatterComponent>) {
        _scatter.Remove(component);
        _scene3D.instanceSets.clear();  // the sets of the field are gone with it
    }

    size_t SceneSpatialSystem::ReloadHeightMaps(PoolString path) {
        size_t count = 0;
        for (const TerrainComponent* const tile : _terrains) {
            if (tile->_heightMap == path) {
                // Every tile registered itself from a non-const member: the list is const for those who only read it
                const_cast<TerrainComponent*>(tile)->ReloadHeightMap();
                ++count;
            }
        }
        return count;
    }

    bool SceneSpatialSystem::PrepareTerrain(UniquePtr<TerrainPreparation>& preparation, const Vec3& placement, float lodDistance,
                                            FunctionRef<IntrusivePtr<TerrainChunkBuild>(const Optional<TerrainView>& view)> start, PassKey<TerrainComponent>) {
        if (_cleanedUp) {
            return true;
        }
        const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer();
        IGpuDevice* const device = renderer ? renderer->GetGpuDevice() : nullptr;
        if (device != nullptr) {
            TakeRenderer(*renderer);
        }
        const Optional<Camera3D> camera = FindViewCamera();
        if (!preparation) {
            if (!_terrainSets.MayPrepare()) {
                return false;
            }
            const bool isSeen = device != nullptr && camera;
            preparation = _terrainSets.Prepare(start(isSeen ? Optional<TerrainView>({camera->position - placement, lodDistance}) : std::nullopt), placement);
        }
        if (device != nullptr) {
            _terrainSets.Upload(camera ? camera->position : placement, [device] { return device; }, [this](const String& reason) { Report(reason); }, CoreManager::GetTime().GetFrameCount());
        }
        return TerrainSets::IsPrepared(*preparation, device != nullptr);
    }

    void SceneSpatialSystem::AddTerrain(const TerrainComponent& component, UniquePtr<TerrainPreparation> ahead, PassKey<TerrainComponent>) {
        _terrains.push_back(&component);
        _terrainSets.Add(component, std::move(ahead));
    }

    void SceneSpatialSystem::RemoveTerrain(const TerrainComponent& component, PassKey<TerrainComponent>) {
        RemoveFrom(_terrains, component);
        _terrainSets.Remove(component);
        _scene3D.instances.clear();
    }

    void SceneSpatialSystem::OnTerrainMaterialChanged(PassKey<TerrainComponent>) {
        _scene3D.instances.clear();
    }

    void SceneSpatialSystem::AddCamera(const Camera3DComponent& component, PassKey<Camera3DComponent>) {
        _cameras.push_back(&component);
        _targetPick.reset();
    }

    void SceneSpatialSystem::RemoveCamera(const Camera3DComponent& component, PassKey<Camera3DComponent>) {
        RemoveFrom(_cameras, component);
        _targetPick.reset();
        if (_viewCamera == &component) {
            _viewCamera = nullptr;  // another one may be made at this address
        }
    }

    void SceneSpatialSystem::AddLight(const DirectionalLightComponent& component, PassKey<DirectionalLightComponent>) {
        _lights.push_back(&component);
    }

    void SceneSpatialSystem::RemoveLight(const DirectionalLightComponent& component, PassKey<DirectionalLightComponent>) {
        RemoveFrom(_lights, component);
    }

    void SceneSpatialSystem::AddLocalLight(const LocalLightComponent& component, PassKey<LocalLightComponent>) {
        _localLights.push_back(&component);
    }

    void SceneSpatialSystem::RemoveLocalLight(const LocalLightComponent& component, PassKey<LocalLightComponent>) {
        RemoveFrom(_localLights, component);
    }

    void SceneSpatialSystem::AddEnvironment(const EnvironmentComponent& component, PassKey<EnvironmentComponent>) {
        _environments.push_back(&component);
    }

    void SceneSpatialSystem::RemoveEnvironment(const EnvironmentComponent& component, PassKey<EnvironmentComponent>) {
        RemoveFrom(_environments, component);
    }

    void SceneSpatialSystem::AddWind(const WindComponent& component, PassKey<WindComponent>) {
        _winds.push_back(&component);
    }

    void SceneSpatialSystem::RemoveWind(const WindComponent& component, PassKey<WindComponent>) {
        RemoveFrom(_winds, component);
    }

    void SceneSpatialSystem::AddEmitter(ParticleEmitter3DComponent& component, PassKey<ParticleEmitter3DComponent>) {
        _emitters.push_back(&component);
    }

    void SceneSpatialSystem::RemoveEmitter(ParticleEmitter3DComponent& component, PassKey<ParticleEmitter3DComponent>) {
        RemoveFrom(_emitters, component);
        _scene3D.billboardGroups.clear();
    }

    void SceneSpatialSystem::AddTarget(const PointerTarget3DComponent& component, PassKey<PointerTarget3DComponent>) {
        _targets.push_back(&component);
        _targetPick.reset();
    }

    void SceneSpatialSystem::RemoveTarget(const PointerTarget3DComponent& component, PassKey<PointerTarget3DComponent>) {
        RemoveFrom(_targets, component);
        _targetPick.reset();
    }

    Optional<String> MakeUndrawn3DNote(IRenderer& renderer, const Scene& scene) {
        const SceneSpatialSystem* const system = scene.FindSystem<SceneSpatialSystem>();
        if (system == nullptr || !system->ShowsDrawable() || renderer.GetGpuDevice() != nullptr) {
            return {};
        }
        return "The renderer {} draws no 3D: the meshes, models, terrain and particles of scene '{}' are in no picture. The 2D is drawn, and clicks, scripts and values work. For the 3D the person "
               "restarts "
               "the program with --control --hidden-window --backend=vulkan in place of --headless"_format(renderer.GetTypeMeta().typeName, scene.GetName().ToStringView());
    }

    Optional<String> FindUndrawn3DNote() {
        const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer();
        const Scene* const scene = CoreManager::FindActiveScene();
        return renderer && scene != nullptr ? MakeUndrawn3DNote(*renderer, *scene) : Optional<String>();
    }

}  // namespace BECore
