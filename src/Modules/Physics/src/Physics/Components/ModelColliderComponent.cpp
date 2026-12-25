#include "ModelColliderComponent.h"

#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <Generated/ModelColliderComponent.gen.hpp>
#include <Physics/Internal/ColliderShapeBuilder.h>

namespace BECore {

    void ModelColliderComponent::SetModel(PoolString model) {
        _model = model;
        OnPropertyWritten("model");
    }

    PoolString ModelColliderComponent::GetModelPath(const SceneNode& node) const {
        if (!_model.Empty()) {
            return _model;
        }
        const IntrusivePtr<ModelRendererComponent> renderer = node.GetComponent<ModelRendererComponent>();
        return renderer ? renderer->_model : PoolString();
    }

    void ModelColliderComponent::CollectAssets(Vector<PoolString>& assets) const {
        assets.push_back(_model);
    }

    void ModelColliderComponent::BuildShape(ColliderShapeBuilder& builder) const {
        builder.RefuseThreeDimensional();
    }

}  // namespace BECore
