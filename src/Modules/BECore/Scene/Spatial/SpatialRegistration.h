#pragma once

#include <BECore/Utils/FunctionRef.h>

namespace BECore {

    class Scene;
    class SceneSpatialSystem;

    /**
     * @brief A spatial component's place in the SceneSpatialSystem of its scene, held as a member of the component
     *
     * The component names the `Add...` and `Remove...` it registers by: they take a PassKey only it can make.
     */
    class SpatialRegistration {
    public:
        /// Makes the system of @p scene when it has none and runs @p add on it. Nothing without a scene
        void Attach(Scene* scene, FunctionRef<void(SceneSpatialSystem&)> add);
        /// Runs @p remove only while registered; GetSystem() is null after it
        void Detach(FunctionRef<void(SceneSpatialSystem&)> remove);

        /// The system from Attach() to Detach(), else null
        [[nodiscard]] SceneSpatialSystem* GetSystem() const {
            return _system;
        }

    private:
        SceneSpatialSystem* _system = nullptr;
    };

}  // namespace BECore
