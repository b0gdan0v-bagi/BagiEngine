#include "PhysicsDebugRender.h"

#include <BECore/Profiler/Profiler.h>
#include <BECore/Renderer/IRenderer.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <Physics/PhysicsDebugDraw.h>
#include <box2d/box2d.h>

namespace BECore {

    namespace {

        /// The render output in metres of the world, @p everything while there is none: Box2D asserts that the box it is given is finite
        b2AABB OutputBounds(const IRenderer& renderer, float unitsPerMeter, const b2AABB& everything) {
            const ViewTransform& view = renderer.GetViewTransform();
            const float width = renderer.GetOutputWidth();
            const float height = renderer.GetOutputHeight();
            if (!(width > 0.0f && height > 0.0f)) {
                return everything;
            }
            const b2AABB bounds{{view.ToViewX(0.0f) / unitsPerMeter, view.ToViewY(0.0f) / unitsPerMeter}, {view.ToViewX(width) / unitsPerMeter, view.ToViewY(height) / unitsPerMeter}};
            return b2IsValidAABB(bounds) ? bounds : everything;
        }

        void CollectWorld(PhysicsWorld2DState& state, const PhysicsDebugDrawOptions& options, const IRenderer& renderer) {
            state.debugGeometry.Begin(state.unitsPerMeter, renderer.GetViewTransform().scale);
            b2DebugDraw draw = state.debugGeometry.MakeCallbacks();
            draw.drawShapes = options.shapes;
            draw.drawBounds = options.bounds;
            draw.drawContacts = options.contacts;
            draw.drawContactNormals = options.contacts;
            draw.drawJoints = options.joints;
            draw.drawingBounds = OutputBounds(renderer, state.unitsPerMeter, draw.drawingBounds);
            b2World_Draw(state.world, &draw);
        }

    }  // namespace

    void DrawPhysicsDebug(PhysicsWorld2DState& state, const PhysicsDebugDrawOptions& options, IRenderer& renderer) {
        if (B2_IS_NULL(state.world)) {
            return;
        }
        BE_PROFILE_SCOPE("DrawPhysicsDebug");
        CollectWorld(state, options, renderer);
        const Span<const int> indices = state.debugGeometry.GetIndices();
        if (indices.empty()) {
            return;
        }
        const ScopedRenderCountersPause pause(renderer);
        renderer.DrawGeometry(nullptr, state.debugGeometry.GetVertices(), indices, 0.0f, 0.0f);
    }

}  // namespace BECore
