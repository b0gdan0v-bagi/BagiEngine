#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <Physics/Components/ColliderComponent.h>

namespace BECore {

    /**
     * @brief The base of the colliders that take their geometry from a model, which only a 3D world has
     *
     * The geometry is the model at rest: every mesh of the `.glb` placed by the node hierarchy of the file, a skinned primitive as stored, in the
     * unit of the model and scaled like every shape (the offset and the nodes' scales and turn apply as they do for a box). An animated model does
     * not move its collider. It is not drawn where the collider is: the node's origin is the model's, and a `RectComponent` of the node, which
     * the renderer draws the model from a corner of, moves nothing here.
     *
     * `model` is the path of the file. Empty is the model of the `ModelRendererComponent` of the collider's own node, if it has one; writing
     * either makes the shape anew at the next step. A model that is missing, does not load or has nothing to build the shape from gives no
     * shape and an error.
     */
    class ModelColliderComponent : public ColliderComponent {
        BE_CLASS(ModelColliderComponent, ICON = shapes, CATEGORY = physics)
    public:
        ModelColliderComponent() = default;
        ~ModelColliderComponent() override = default;

        /// The file the field names; empty follows the renderer of the node
        BE_CPP_ONLY("a script reads the field model") [[nodiscard]] PoolString GetModel() const {
            return _model;
        }
        BE_CPP_ONLY("a script writes the field model") void SetModel(PoolString model);

        /// The field when set, else the model of the ModelRendererComponent on @p node (not above it), else empty
        [[nodiscard]] PoolString GetModelPath(const SceneNode& node) const override;
        /// The model of the field alone: that of the renderer it follows when empty is the renderer's to name
        void CollectAssets(Vector<PoolString>& assets) const override;

        [[nodiscard]] bool IsThreeDimensionalOnly() const override {
            return true;
        }

        using ColliderComponent::BuildShape;
        void BuildShape(ColliderShapeBuilder& builder) const override;
        /// Pure so that the generator takes the class as abstract and registers no bare one in the factory
        void BuildShape(ColliderShapeBuilder3D& builder) const override = 0;

    private:
        BE_REFLECT_FIELD BE_FIELD_ATTRS(asset(Model)) PoolString _model;
    };

}  // namespace BECore
