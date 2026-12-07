#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Utils/Singleton.h>

namespace BECore {

    /// What is drawn of the physics of the active scene, over it (`Physics/CLAUDE.md`, "Debug draw")
    struct PhysicsDebugDrawOptions {
        BE_CLASS(PhysicsDebugDrawOptions)

        BE_REFLECT_FIELD bool enabled = false;  // nothing below is drawn without it
        BE_REFLECT_FIELD bool shapes = true;
        BE_REFLECT_FIELD bool bounds = false;   // the boxes the broad phase tests
        BE_REFLECT_FIELD bool contacts = true;  // points and normals
        BE_REFLECT_FIELD bool joints = true;
    };

    /// The options of the process, the same for every scene and across a Play and a Stop; not saved. Main thread only
    class PhysicsDebugDraw : public Singleton<PhysicsDebugDraw> {
    public:
        [[nodiscard]] PhysicsDebugDrawOptions& GetOptions() {
            return _options;
        }

    private:
        friend class Singleton<PhysicsDebugDraw>;

        PhysicsDebugDraw() = default;

        PhysicsDebugDrawOptions _options;
    };

}  // namespace BECore
