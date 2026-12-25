#include "OriginShiftComponent.h"

#include <BECore/Scene/Scene.h>
#include <Generated/OriginShiftComponent.gen.hpp>

namespace BECore {

    void OriginShiftComponent::OnAttached() {
        if (Scene* const scene = GetNode().TryGetScene()) {
            _scene = scene;
            _scene->AddOriginFocus(*this, {});
        }
    }

    void OriginShiftComponent::OnDetached() {
        if (_scene != nullptr) {
            _scene->RemoveOriginFocus(*this, {});
            _scene = nullptr;
        }
    }

    Vec3d OriginShiftComponent::GetOrigin() const {
        const Scene* const scene = TryGetScene();
        return scene != nullptr ? scene->GetOrigin() : Vec3d{};
    }

    Vec3 OriginShiftComponent::ToScene(const Vec3d& place) const {
        return (place - GetOrigin()).ToFloat();
    }

    Vec3d OriginShiftComponent::ToPlace(const Vec3& position) const {
        return Vec3d(position) + GetOrigin();
    }

}  // namespace BECore
