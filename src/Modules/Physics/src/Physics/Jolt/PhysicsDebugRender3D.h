#pragma once

namespace BECore {

    class IRenderer;
    class Scene;
    struct PhysicsDebugDrawOptions;
    struct PhysicsWorld3DState;

    /**
     * @brief Draws what @p options ask for of @p state over @p scene with one DrawGeometry() call, which the draw counters do not see
     *
     * Wireframes through the camera of the scene's 3D pass, so nothing without one, and nothing for a scene that the 3D world does not simulate. Of
     * the Jolt world; without one, the outlines of the colliders where a build would put them and the ropes as a step would lay them. Writes nothing
     * that a step reads.
     */
    void DrawPhysicsDebug3D(PhysicsWorld3DState& state, Scene& scene, const PhysicsDebugDrawOptions& options, IRenderer& renderer);

}  // namespace BECore
