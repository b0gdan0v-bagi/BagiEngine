#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Memory/Pooled.h>
#include <BECore/Model/ModelPose.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Resource/ResourceHandle.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class SceneSpatialSystem;

    /**
     * @brief The model of a `.glb` file shown in 3D at the node's world matrix, in a pose of its own (`Scene/Spatial/CLAUDE.md`)
     *
     * It is the skeleton of what it shows: it holds the pose and what the pose gives (a matrix per node of the model, a palette per skin), at
     * rest after a load. The model and the material are loaded at the attach and on OnPropertyWritten().
     */
    class ModelRendererComponent : public IComponent {
        BE_CLASS(ModelRendererComponent, ICON = axis - 3d, CATEGORY = render)
    public:
        BE_POOLED_SINGLE_THREAD(ModelRendererComponent)

        ModelRendererComponent() = default;
        ~ModelRendererComponent() override = default;

        bool HasOnDraw() const override {
            return false;
        }
        bool IsSpatial() const override {
            return true;
        }
        void OnAttached() override;
        void OnDetached() override;
        void CollectAssets(Vector<PoolString>& assets) const override;
        void OnPropertyWritten(StringView field) override;
        bool WantsInspectorWrites() const override {
            return true;
        }

        /// Names this renderer in the MeshInstance::motionId of what it draws: no other one of its scene gets the value, also after this one is gone.
        /// Set at each attach; 0 before the first
        BE_CPP_ONLY("engine: SceneSpatialSystem") [[nodiscard]] uint32_t GetMotionOwner() const {
            return _motionOwner;
        }

        /// Takes the model `_model` names, at rest, and the material `_materialPath` names: for code that writes either
        BE_CPP_ONLY("engine: SceneSpatialSystem and the Generate panel") void ReloadModel();

        /// OverrideModelMaterials() with the material of `_materialPath` over @p instances, what the model appended; nothing without one
        BE_CPP_ONLY("engine: SceneSpatialSystem") void OverrideMaterials(Span<MeshInstance> instances) const;

        /// Empty while `_model` names no model that loaded
        BE_CPP_ONLY("a call carries no ModelResource") [[nodiscard]] const IntrusivePtr<ModelResource>& GetModel() const {
            return _resource;
        }

        /// How often a model was taken (ReloadModel()). Each time the pose is at rest again, so what drives it compares this
        BE_CPP_ONLY("engine: the animator and the ropes") [[nodiscard]] uint32_t GetLoadCount() const {
            return _loadCount;
        }

        BE_CPP_ONLY("a call carries no ModelPose") [[nodiscard]] const ModelPose& GetPose() const {
            return _pose;
        }

        /**
         * @brief Shows the model in @p pose, the only way to move its nodes. Allocates nothing.
         * @param pose of this model (ResetToRest() of its data sizes one); another one, or any without a model, is ignored
         */
        BE_CPP_ONLY("a call carries no ModelPose") void SetPose(const ModelPose& pose);

        /// From the space of each node to that of the model, in the pose; empty without a model
        BE_CPP_ONLY("a call carries no Span") [[nodiscard]] Span<const Mat4> GetNodeMatrices() const {
            return {_nodeMatrices.data(), _nodeMatrices.size()};
        }

        /// ComputeSkinPalette() of each skin of the model in the pose; empty without a model
        BE_CPP_ONLY("a call carries no Span") [[nodiscard]] Span<const Vector<Mat4>> GetSkinPalettes() const {
            return {_palettes.data(), _palettes.size()};
        }

        /// A box around what is drawn, in the space of the model, made at the first call after a pose; empty without anything to draw
        BE_CPP_ONLY("a call carries no ModelBounds") [[nodiscard]] const Optional<ModelBounds>& GetPoseBounds() const;

        BE_REFLECT_FIELD BE_FIELD_ATTRS(asset(Model)) PoolString _model;  ///< empty shows nothing
        /// A `.material.xml` every primitive is drawn with; empty: the materials of the model
        BE_REFLECT_FIELD BE_FIELD_ATTRS(asset(Material)) PoolString _materialPath;
        /// Cull the skinned meshes by their box in the pose, taken over every joint each frame, and not by the box of every pose of the model made
        /// at its first draw (ModelRenderData::AppendInstances()): for a model whose layers, fades or a pose set by code reach past that box
        BE_REFLECT_FIELD bool _exactBounds = false;
        BE_REFLECT_FIELD bool _receiveDecals = true;  ///< MeshInstance::receiveDecals of what it draws

    private:
        void ComputeMatrices();
        void LoadChangedMaterial();

        IntrusivePtr<ModelResource> _resource;
        ResourceHandle<MaterialResource> _material;
        PoolString _loadedMaterialPath;
        PoolString _loadedPath;  // what ReloadModel() last asked for, so a model that failed is not asked for at every write
        ModelPose _pose;
        Vector<Mat4> _nodeMatrices;
        Vector<Vector<Mat4>> _palettes;
        mutable Optional<ModelBounds> _poseBounds;
        mutable bool _arePoseBoundsStale = true;
        SceneSpatialSystem* _system = nullptr;  // set while registered
        uint32_t _loadCount = 0;
        uint32_t _motionOwner = 0;
    };

}  // namespace BECore
