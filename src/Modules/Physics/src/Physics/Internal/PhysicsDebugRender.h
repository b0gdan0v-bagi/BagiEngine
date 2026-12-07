#pragma once

namespace BECore {

    class IRenderer;
    struct PhysicsDebugDrawOptions;
    struct PhysicsWorld2DState;

    /**
     * @brief Draws what @p options ask for of @p state over its scene with one DrawGeometry() call, which the draw counters do not see
     *
     * Of the Box2D world; without one, the outlines of the colliders where a build would put them.
     */
    void DrawPhysicsDebug(PhysicsWorld2DState& state, const PhysicsDebugDrawOptions& options, IRenderer& renderer);

}  // namespace BECore
