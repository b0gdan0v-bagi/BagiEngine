#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Utils/Singleton.h>

namespace BECore {

    /// What is drawn of the physics of the active scene, over it (`Physics/CLAUDE.md`, "Debug draw")
    struct PhysicsDebugDrawOptions {
        BE_CLASS(PhysicsDebugDrawOptions)

        // In key order: this is also the answer of `physics_debug_draw`, written as declared
        BE_REFLECT_FIELD bool bounds = false;   // the boxes the broad phase tests
        BE_REFLECT_FIELD bool contacts = true;  // points and normals
        BE_REFLECT_FIELD bool enabled = false;  // nothing of the others is drawn without it
        BE_REFLECT_FIELD bool joints = true;
        BE_REFLECT_FIELD bool shapes = true;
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
