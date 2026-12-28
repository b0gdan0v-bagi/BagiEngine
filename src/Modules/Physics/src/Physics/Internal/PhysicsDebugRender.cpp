#include "PhysicsDebugRender.h"

#include <BECore/Profiler/Profiler.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Scene/SceneNode.h>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Components/PhysicsWorld2DComponent.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <Physics/PhysicsDebugDraw.h>
#include <box2d/box2d.h>

namespace BECore {

    namespace {

        /// The size Box2D draws the end point of a chain segment with, in output pixels
        constexpr float kChainPointPixels = 4.0f;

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

        /// The colour of Box2D's draw for a shape of a body that has not moved yet
        b2HexColor PreviewColor(RigidBodyType type, bool sensor) {
            if (sensor) {
                return b2_colorWheat;
            }
            switch (type) {
                case RigidBodyType::Static:
                    return b2_colorPaleGreen;
                case RigidBodyType::Kinematic:
                    return b2_colorRoyalBlue;
                case RigidBodyType::Dynamic:
                    break;
            }
            return b2_colorPink;
        }

        /// As Box2D draws the shape made of @p geometry on a body at @p pose
        void AddShape(PhysicsDebugGeometry& buffer, const ColliderGeometry& geometry, const b2Transform& pose, RigidBodyType type, bool sensor) {
            // A chain is never a sensor
            const b2HexColor color = PreviewColor(type, sensor && geometry.kind != ColliderShapeKind::Chain);
            switch (geometry.kind) {
                case ColliderShapeKind::None:
                    break;
                case ColliderShapeKind::Circle:
                    buffer.AddTurnedCircle(pose, geometry.circle.center, geometry.circle.radius, color);
                    break;
                case ColliderShapeKind::Polygon:
                    buffer.AddPolygon(pose, {geometry.polygon.vertices, static_cast<size_t>(geometry.polygon.count)}, geometry.polygon.radius, color);
                    break;
                case ColliderShapeKind::Capsule:
                    buffer.AddCapsule(b2TransformPoint(pose, geometry.capsule.center1), b2TransformPoint(pose, geometry.capsule.center2), geometry.capsule.radius, color);
                    break;
                case ColliderShapeKind::Chain: {
                    const size_t count = geometry.chain.size();
                    for (size_t i = 0; i < (geometry.loop ? count : count - 1); ++i) {
                        const b2Vec2 from = b2TransformPoint(pose, geometry.chain[i]);
                        const b2Vec2 to = b2TransformPoint(pose, geometry.chain[(i + 1) % count]);
                        buffer.AddLine(from, to, color);
                        buffer.AddPoint(to, kChainPointPixels, color);
                    }
                    break;
                }
            }
        }

        /// The outlines of the colliders where a build would put their shapes. Reads the components alone: nothing of the world changes or is logged
        void CollectColliders(PhysicsWorld2DState& state, const IRenderer& renderer) {
            // Refusals are left to content_validate and the step: a message here would be made anew on every frame
            const float unitsPerMeter =
                state.worlds.IsEmpty() ? PhysicsLimits::kDefaultUnitsPerMeter : TakenUnitsPerMeter(state.worlds.GetRunner()->GetUnitsPerMeter(), PhysicsLimits::kDefaultUnitsPerMeter);
            state.debugGeometry.Begin(unitsPerMeter, renderer.GetViewTransform().scale);
            for (const PhysicsColliderRecord& record : state.colliders.GetAll()) {
                const ColliderComponent* const collider = record.component;
                if (collider == nullptr || !collider->IsEnabled()) {
                    continue;
                }
                const SceneNode* const bodyNode = FindBodyNode(collider->GetNode());
                if (bodyNode == nullptr) {
                    continue;
                }
                const RigidBodyComponent& body = *FindBodyComponent(*bodyNode);
                // Box2D draws no disabled body
                const Optional<PhysicsBodyPlace> placed =
                    body.IsEnabled() ? PlaceBodyWithoutWorld(*bodyNode, body.GetBodyType() == RigidBodyType::Dynamic, unitsPerMeter) : Optional<PhysicsBodyPlace>{};
                if (!placed) {
                    continue;
                }
                Optional<ColliderPlacement> placement = PlaceCollider(*bodyNode, placed->above, collider->GetNode(), collider->GetOffset(), unitsPerMeter);
                if (!placement || !IsUsableOffset(collider->GetOffset())) {
                    continue;
                }
                placement->onDynamicBody = body.GetBodyType() == RigidBodyType::Dynamic;
                ColliderShapeBuilder builder(*placement);
                builder.SwapChainStorage(state.debugChain);
                collider->BuildShape(builder);
                AddShape(state.debugGeometry, builder.GetGeometry(), placed->pose, body.GetBodyType(), collider->IsSensor());
                builder.SwapChainStorage(state.debugChain);
            }
        }

    }  // namespace

    void DrawPhysicsDebug(PhysicsWorld2DState& state, const PhysicsDebugDrawOptions& options, IRenderer& renderer) {
        const bool built = B2_IS_NON_NULL(state.world);
        if (!built && !options.shapes) {
            return;
        }
        BE_PROFILE_SCOPE("DrawPhysicsDebug");
        if (built) {
            CollectWorld(state, options, renderer);
        } else {
            CollectColliders(state, renderer);
        }
        const Span<const int> indices = state.debugGeometry.GetIndices();
        if (indices.empty()) {
            return;
        }
        const ScopedRenderCountersPause pause(renderer);
        renderer.DrawGeometry(nullptr, state.debugGeometry.GetVertices(), indices, 0.0f, 0.0f);
    }

}  // namespace BECore
