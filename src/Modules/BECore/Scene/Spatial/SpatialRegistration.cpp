#include "SpatialRegistration.h"

#include <BECore/Scene/Scene.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>

namespace BECore {

    void SpatialRegistration::Attach(Scene* scene, FunctionRef<void(SceneSpatialSystem&)> add) {
        if (scene != nullptr) {
            _system = &scene->GetOrMakeSystem<SceneSpatialSystem>();
            add(*_system);
        }
    }

    void SpatialRegistration::Detach(FunctionRef<void(SceneSpatialSystem&)> remove) {
        if (_system != nullptr) {
            remove(*_system);
            _system = nullptr;
        }
    }

}  // namespace BECore
