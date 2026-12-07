#pragma once

namespace BECore {

    class IRenderer;
    struct PhysicsDebugDrawOptions;
    struct PhysicsWorld2DState;

    /// Draws what @p options ask for of @p state over its scene with one DrawGeometry() call, which the draw counters do not see
    void DrawPhysicsDebug(PhysicsWorld2DState& state, const PhysicsDebugDrawOptions& options, IRenderer& renderer);

}  // namespace BECore
