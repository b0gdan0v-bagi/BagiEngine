#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Model/ModelRenderData.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Scene/SceneSystem.h>
#include <BECore/Scene/Spatial/ModelPreparation.h>
#include <BECore/Scene/Spatial/ScatterSets.h>
#include <BECore/Scene/Spatial/SpatialMeshKey.h>
#include <BECore/Scene/Spatial/WindClock.h>
#include <BECore/Terrain/TerrainSets.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/PassKey.h>
#include <Events/ModelEvents.h>
#include <Events/RenderEvents.h>
#include <Events/SubscriptionHolder.h>
#include <cstdint>

namespace BECore {

    class Camera3DComponent;
    class DecalComponent;
    class DirectionalLightComponent;
    class EnvironmentComponent;
    class IComponent;
    class IRenderer;
    class LocalLightComponent;
    class MeshRendererComponent;
    class ModelRendererComponent;
    class ModelScatterComponent;
    class ParticleEmitter3DComponent;
    class PointerTarget3DComponent;
    class Scene;
    class SceneNode;
    class TerrainComponent;
    class WindComponent;
    struct Ray3;

    /// Who a pick is for: the pointer of a game, or the editor, which also takes what a player does not see (`Scene/Spatial/CLAUDE.md`, "Picking")
    CORE_ENUM(SpatialPickKind, uint8_t, Pointer, Editor)

    /// What SceneSpatialSystem::PickAt() found
    struct SpatialHit {
        const IComponent* component = nullptr;  ///< a MeshRendererComponent, a ModelRendererComponent, or a shape of a system on a node with neither
        float depth = 0.0f;                     ///< the view depth of the point where the ray enters it
    };

    /**
     * @brief The 3D of one scene: its mesh and model renderers, scattered models, terrain tiles, particle emitters, cameras, lights and pointer targets, and what they hold on the renderer
     * (`Scene/Spatial/CLAUDE.md`)
     *
     * A spatial component makes it as it is attached, and Scene::Draw() runs it before the 2D draws. What it made on a renderer goes, after
     * WaitIdle(), for another renderer, with the scene and on the application's clean-up, after which it draws nothing.
     */
    class SceneSpatialSystem final : public SceneSystem, public SubscriptionHolder {
    public:
        explicit SceneSpatialSystem(Scene& scene);
        ~SceneSpatialSystem() override;

        /// The 3D passes of the scene, into the whole output over what is there; a reason not to draw is logged once per renderer
        void Draw();

        /// Drops the kept pick and moves what the renderer remembers of the previous picture. All else is read from the components at each Fill()
        /// and pick, which the shift has moved
        void OnOriginShift(const OriginShift& shift) override;

        /// The next Draw() that reaches the renderer fills @p costs, each source named by what stands for it here (`FrameCosts`). Held until then,
        /// and dropped when nobody else holds it
        void RequestFrameCosts(IntrusivePtr<FrameCosts> costs) {
            _frameCosts = std::move(costs);
        }

        /// Renderer3D::SetCullingEnabled() of the renderer of these passes
        void SetCullingEnabled(bool enabled) {
            _renderer3D.SetCullingEnabled(enabled);
        }

        /// What the pictures of these passes show from now on (`PostSettings::view`): a debug view of a running app, which no camera or content file
        /// holds. Like the camera's post steps, read only with a tonemap
        void SetPostView(PostView view) {
            _view = view;
        }

        /**
         * @brief The part of Draw() before it records: reads the components into the scene of the pass, makes the meshes and models it
         * lacks on @p renderer and drops those no renderer component has a use for. A wind that moves a set asks for the next frame as a
         * decorative loop. The moment of the picture (Scene3D::temporal) is the game frame, with a new cut for another view camera or its
         * CutHistory(), and its time is the game time as the screen sees it: divided by the time scale, and never going back. A steady frame
         * allocates nothing.
         * @return false when there is nothing to draw, or nothing to draw it with
         */
        bool Fill(IRenderer& renderer);

        /**
         * @brief Gets @p resource ready ahead of the first draw that shows it, which then decodes no image: the images are decoded on the
         * pool and the model is uploaded to the renderer, at most one model a frame. Main thread; asked every update until true.
         *
         * @p preparation keeps what was made: hold it until the renderer components of the model are attached; dropping it gives up.
         * True at once, with nothing made, when there is nothing to do it for: no renderer with a GPU device, or one that decodes on no
         * other thread (IRenderer::GetPoolImageDecoder()).
         */
        [[nodiscard]] bool PrepareModel(const IntrusivePtr<ModelResource>& resource, IntrusivePtr<ModelPreparation>& preparation);
        /// Lets go of a preparation whose model will not be drawn, at once: when nobody else holds it, what was made ahead for it goes too
        void GiveUp(IntrusivePtr<ModelPreparation>& preparation);

        /**
         * @brief Gets the ground of a tile that will stand at @p placement ready ahead of its attach, as TerrainComponent::PrepareAttach() asks it:
         * the heights, and with a camera and a GPU device the meshes of the levels the camera asks of it there, uploaded
         *
         * @p preparation is null at first and keeps what was made: AddTerrain() takes it, and dropping it gives up. @p start starts the build,
         * once there is room for it among the others. Main thread; asked every update until true.
         */
        [[nodiscard]] bool PrepareTerrain(UniquePtr<TerrainPreparation>& preparation, const Vec3& placement, float lodDistance,
                                          FunctionRef<IntrusivePtr<TerrainChunkBuild>(const Optional<TerrainView>& view)> start, PassKey<TerrainComponent>);

        /// What the last Fill() left; emptied by a renderer that leaves or takes another model or material, whose joints and material the instances
        /// point into. The billboard groups point into the emitters and are good until the next update of the scene only
        [[nodiscard]] const Scene3D& GetFilledScene() const {
            return _scene3D;
        }

        /// Whether the component takes part in the picture: enabled, on a node that is visible and not hidden by the editor, up to the root
        [[nodiscard]] static bool IsShown(const IComponent& component);

        /// Whether a shown mesh, model, scattered model, terrain tile or particle emitter is here: what a renderer with no GPU device leaves out of the picture
        [[nodiscard]] bool ShowsDrawable() const;

        /// The camera the pass and the pick look through: the first shown one in registration order, empty without one
        [[nodiscard]] Optional<Camera3D> FindViewCamera() const;

        /// The lights of the picture: those of the first shown DirectionalLightComponent, else the defaults of Scene3D
        [[nodiscard]] Lights3D FindLights() const;

        /// The mesh renderers of the scene, shown or not, in the order they registered
        [[nodiscard]] const Vector<const MeshRendererComponent*>& GetRenderers() const {
            return _renderers;
        }

        /// The model renderers of the scene, shown or not, in the order they registered
        [[nodiscard]] const Vector<const ModelRendererComponent*>& GetModelRenderers() const {
            return _modelRenderers;
        }

        /// The terrain tiles of the scene, shown or not, in the order they registered
        [[nodiscard]] const Vector<const TerrainComponent*>& GetTerrains() const {
            return _terrains;
        }

        /// TerrainComponent::ReloadHeightMap() of every tile whose `heightMap` is @p path; the number of them
        size_t ReloadHeightMaps(PoolString path);

        /// The target that takes the pointer on what @p drawn shows: the first enabled one on its node, else on the nearest node above that has one
        [[nodiscard]] const PointerTarget3DComponent* FindTargetOf(const IComponent& drawn) const;

        /**
         * @brief What is nearest to the camera under @p outputPoint, in pixels of the output the scene last drew into: a shown mesh or model, at
         * the solid shape of its node where a system has one, or a shape on a node that draws none (`Scene/Spatial/CLAUDE.md`, "Picking").
         *
         * Reads the components as they are now and needs no GPU device. Empty without a camera, before the first draw and off the output.
         * A pick of an unchanged scene allocates nothing.
         */
        [[nodiscard]] Optional<SpatialHit> PickAt(const Vec2& outputPoint, SpatialPickKind kind = SpatialPickKind::Pointer) const;

        /**
         * @brief The 3D pointer target under @p outputPoint: that of what PickAt() finds there, null without a hit or a target of it
         *
         * Inside a dispatch of UIInput the pick is made once and kept for every target that asks about the same point, until a mesh or
         * model renderer, a camera or a target joins or leaves. Outside one it is made at every call.
         */
        [[nodiscard]] const PointerTarget3DComponent* FindTargetAt(const Vec2& outputPoint);

        /// @return MeshRendererComponent::GetMotionOwner()
        uint32_t AddRenderer(const MeshRendererComponent& component, PassKey<MeshRendererComponent>);
        void RemoveRenderer(const MeshRendererComponent& component, PassKey<MeshRendererComponent>);
        /// @return ModelRendererComponent::GetMotionOwner()
        uint32_t AddModel(const ModelRendererComponent& component, PassKey<ModelRendererComponent>);
        void RemoveModel(const ModelRendererComponent& component, PassKey<ModelRendererComponent>);
        /// A model renderer took another model or material, or none
        void OnModelChanged(PassKey<ModelRendererComponent>);
        void AddScatter(const ModelScatterComponent& component, PassKey<ModelScatterComponent>);
        void RemoveScatter(const ModelScatterComponent& component, PassKey<ModelScatterComponent>);
        /// A mesh renderer took other textures or material files
        void OnMaterialChanged(PassKey<MeshRendererComponent>);
        void AddDecal(const DecalComponent& component, PassKey<DecalComponent>);
        void RemoveDecal(const DecalComponent& component, PassKey<DecalComponent>);
        /// A decal took another texture or material file
        void OnDecalMaterialChanged(PassKey<DecalComponent>);
        void AddCamera(const Camera3DComponent& component, PassKey<Camera3DComponent>);
        void RemoveCamera(const Camera3DComponent& component, PassKey<Camera3DComponent>);
        void AddLight(const DirectionalLightComponent& component, PassKey<DirectionalLightComponent>);
        void RemoveLight(const DirectionalLightComponent& component, PassKey<DirectionalLightComponent>);
        void AddLocalLight(const LocalLightComponent& component, PassKey<LocalLightComponent>);
        void RemoveLocalLight(const LocalLightComponent& component, PassKey<LocalLightComponent>);
        void AddEnvironment(const EnvironmentComponent& component, PassKey<EnvironmentComponent>);
        void RemoveEnvironment(const EnvironmentComponent& component, PassKey<EnvironmentComponent>);
        void AddWind(const WindComponent& component, PassKey<WindComponent>);
        void RemoveWind(const WindComponent& component, PassKey<WindComponent>);
        void AddEmitter(ParticleEmitter3DComponent& component, PassKey<ParticleEmitter3DComponent>);
        void RemoveEmitter(ParticleEmitter3DComponent& component, PassKey<ParticleEmitter3DComponent>);
        void AddTerrain(const TerrainComponent& component, UniquePtr<TerrainPreparation> ahead, PassKey<TerrainComponent>);
        void RemoveTerrain(const TerrainComponent& component, PassKey<TerrainComponent>);
        /// A terrain tile took another texture or material file
        void OnTerrainMaterialChanged(PassKey<TerrainComponent>);
        void AddTarget(const PointerTarget3DComponent& component, PassKey<PointerTarget3DComponent>);
        void RemoveTarget(const PointerTarget3DComponent& component, PassKey<PointerTarget3DComponent>);

    private:
        struct SharedMesh {
            IntrusivePtr<Mesh> body;  // both empty for a shape with no geometry, or one the renderer refused
            IntrusivePtr<Mesh> face;
            uint64_t lastFill = 0;  // the last Fill() that found a renderer component of this key
        };

        struct SharedModel {
            IntrusivePtr<ModelResource> resource;  // held, so that no other model gets its address while it is the key
            IntrusivePtr<ModelRenderData> data;    // empty when the renderer refused it
            uint64_t lastFill = 0;
        };

        /// The last FindTargetAt() of a dispatch
        struct TargetPick {
            uint64_t dispatch = 0;
            Vec2 point;
            const PointerTarget3DComponent* target = nullptr;  // compared only
        };

        /// What the systems of the scene have of the solid shapes of a node
        struct NodeShape {
            bool isSolid = false;   ///< one of its components has a solid shape that takes part
            Optional<float> enter;  ///< the nearest of the parameters where the ray enters one
        };

        [[nodiscard]] NodeShape FindSolidShape(const SceneNode& node, const Ray3& ray, float reach) const;
        [[nodiscard]] SharedMesh* FindMesh(const SpatialMeshKey& key);
        SharedMesh& MakeMesh(IGpuDevice& device, const SpatialMeshKey& key);
        [[nodiscard]] SharedModel* FindModel(const ModelResource& resource);
        /// @p ahead is what was decoded ahead of a draw; without it the images are decoded here
        SharedModel& MakeModel(IRenderer& renderer, const IntrusivePtr<ModelResource>& resource, Optional<ModelPixels> ahead = {});
        /// Release() for a renderer that is not the one everything was made on
        void TakeRenderer(IRenderer& renderer);
        void DropGivenUpPreparations();
        /// Uploads the first preparation whose images are decoded, unless one was uploaded this frame
        void UploadPrepared(IRenderer& renderer);
        [[nodiscard]] IGpuDevice* FindDevice(IRenderer& renderer);
        void DropUnused(IRenderer& renderer);
        void Report(const String& reason);
        /// The colour table strip at @p path, loaded when the path is not the one held (also when that load failed: no retry until it changes); empty for no path or a strip that cannot be had
        [[nodiscard]] IntrusivePtr<ITexture> FindLut(IRenderer& renderer, PoolString path);
        /// TerrainSets::Fill() of this frame: its number when the ground may be drawn with the meshes it has while others are made in the background.
        /// Empty where the picture must not depend on how fast that goes (the manual clock) or has to show what was asked at once (the scenes are
        /// edited, a shot with an eye of its own)
        [[nodiscard]] Optional<uint64_t> FindGroundWaitFrame() const;
        /// The view camera of the pass and the settings it brings, or the eye of a shot; @p camera is the first shown one, or null
        void FillCamera(IRenderer& renderer, const Camera3DComponent* camera);
        void FillMeshRenderers(ScatterSets::FindDevice findDrawDevice, FrameCosts* costs);
        /// After FillCamera(): the level of detail of a model depends on where it is seen from
        void FillModelRenderers(IRenderer& renderer, ScatterSets::FindDevice findDrawDevice, FrameCosts* costs, uint32_t levelSkip);
        /// The lights, the environment with its fog, the wind and the decals. After the instance sets: they say whether the wind moves anything
        void FillLightsAndSurroundings(IRenderer& renderer);
        /// Puts the environment @p component names into the scene of the pass, with the component's own fields: the files are loaded when a path is
        /// not the one held (also when that load failed: no retry until one changes). No environment for no component, no path, a file that cannot be
        /// had and a renderer with no GPU device
        void FillEnvironment(IRenderer& renderer, const EnvironmentComponent* component);
        /// Loads _environment from the held paths, _environmentPath not being empty. A second sky that cannot be had or paired leaves the first alone
        void LoadEnvironment(IRenderer& renderer);
        /// The wind of @p component (none: still). After the instance sets, which say whether it moves anything
        void FillWind(const WindComponent* component);
        /// The moment, its time and the cut of the picture seen through @p camera (null: none)
        void FillTemporal(const Camera3DComponent* camera);
        /// Asks for the next frame while a new moment would still change a still picture: refine an anti-aliased one, or take the streaks out of
        /// a blurred one
        void KeepRefining();
        /// Waits for the GPU and lets go of everything made on a renderer
        void Release();
        void OnApplicationCleanUp();
        void OnDeviceReset(const RenderEvents::DeviceResetEvent& event);
        /// The model renderers of the reloaded file take the new model; no field of theirs is written
        void OnModelReloaded(const ModelEvents::ModelReloadedEvent& event);

        Scene& _scene;
        // In the order they registered: the first camera and light that count are the ones used, and the instances are drawn in this order
        Vector<const MeshRendererComponent*> _renderers;
        Vector<const ModelRendererComponent*> _modelRenderers;
        Vector<const Camera3DComponent*> _cameras;
        Vector<const DirectionalLightComponent*> _lights;
        Vector<const LocalLightComponent*> _localLights;
        Vector<const EnvironmentComponent*> _environments;
        Vector<const WindComponent*> _winds;
        Vector<ParticleEmitter3DComponent*> _emitters;  // not const: a Fill() builds their billboards
        Vector<const PointerTarget3DComponent*> _targets;
        Vector<const TerrainComponent*> _terrains;
        Vector<const DecalComponent*> _decals;
        Optional<TargetPick> _targetPick;
        HashMap<SpatialMeshKey, SharedMesh, SpatialMeshKeyHash> _meshes;
        HashMap<const ModelResource*, SharedModel> _models;
        Vector<IntrusivePtr<ModelPreparation>> _preparations;  // one a model; only this holds one that was given up
        Optional<uint64_t> _uploadFrame;                       // of the last UploadPrepared() that uploaded
        ScatterSets _scatter;
        TerrainSets _terrainSets;
        Renderer3D _renderer3D;
        Scene3D _scene3D;
        IntrusivePtr<FrameCosts> _frameCosts;  // asked for and not yet drawn; a Fill() names its sources
        PostView _view = PostView::Picture;
        IntrusivePtr<ITexture> _lut;           // of _lutPath, a data texture of the renderer of _rendererId
        PoolString _lutPath;                   // what the camera named when _lut was asked for, also when it failed
        Optional<Environment3D> _environment;  // the texture and irradiance of the two paths below, with the fields of the component: the picture's environment
        PoolString _environmentPath;           // what the component named when _environment was asked for, also when it failed
        PoolString _blendEnvironmentPath;      // its second sky then
        WindClock _windClock;
        const Camera3DComponent* _viewCamera = nullptr;  // of the last Fill(); compared only
        uint32_t _viewCameraCuts = 0;                    // its GetHistoryCuts() then
        uint64_t _cut = 0;
        bool _lastFillWasShot = false;  // through Scene::ShotOverride::eye
        Optional<double> _totalTime;    // the app's total time at the last FillTemporal()
        double _seconds = 0.0;          // TemporalFrame::seconds, summed from the growth of the app's total time
        uint64_t _drawnFrame = 0;       // the moment of the last picture drawn
        uint32_t _motionOwners = 0;     // handed out so far; 0 names nobody
        Vector<String> _reported;       // the reasons logged for the renderer of _rendererId
        uint64_t _rendererId = 0;       // 0 is never an id
        uint64_t _fillCount = 0;
        bool _rendered = false;  // _renderer3D may hold objects of the renderer
        bool _reportedNoDevice = false;
        bool _warnedNoCamera = false;
        bool _cleanedUp = false;
    };

    /// What a control answer says of the 3D of @p scene that is not in the picture of @p renderer. Empty when the renderer has a GPU device or the
    /// scene shows no mesh, model, terrain or particle emitter
    [[nodiscard]] Optional<String> MakeUndrawn3DNote(IRenderer& renderer, const Scene& scene);

    /// MakeUndrawn3DNote() of the application's renderer and active scene; empty without either
    [[nodiscard]] Optional<String> FindUndrawn3DNote();

}  // namespace BECore
