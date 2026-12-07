#include "MeshRendererComponent.h"

#include <BECore/Scene/Scene.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Generated/MeshRendererComponent.gen.hpp>
#include <cmath>

namespace BECore {

    namespace {

        float FiniteOrZero(float value) {
            return std::isfinite(value) ? value : 0.0f;
        }

    }  // namespace

    void MeshRendererComponent::OnAttached() {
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

}  // namespace BECore
