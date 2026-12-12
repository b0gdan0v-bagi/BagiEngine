#include "PhysicsDebugRender3D.h"

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Geometry/AABox.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Collision/CollisionCollector.h>
#include <Jolt/Physics/Collision/ShapeFilter.h>
#include <Jolt/Physics/Collision/TransformedShape.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
// clang-format on
#include <BECore/Profiler/Profiler.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Internal/PhysicsDebugStyle.h>
#include <Physics/Jolt/JoltRuntime.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>
#include <Physics/PhysicsDebugDraw.h>
#include <box2d/types.h>
#include <numbers>

namespace BECore {

    namespace {

        // A contact as Box2D's draw shows one that lasts: the size of its point and the length of its normal
        constexpr float kContactPointPixels = 5.0f;
        constexpr float kContactNormalMetres = 0.3f;

        /// The colour Box2D's draw gives the same thing, so both worlds read alike
        Color ToColor(b2HexColor color) {
            return ToDebugColor(static_cast<uint32_t>(color));
        }

        /// The colour of a shape of a body of @p type; @p awake and @p massless are only asked of a dynamic one
        Color ShapeColor(RigidBodyType type, bool sensor, bool awake, bool massless) {
            if (sensor) {
                return ToColor(b2_colorWheat);
            }
            switch (type) {
                case RigidBodyType::Static:
                    return ToColor(b2_colorPaleGreen);
                case RigidBodyType::Kinematic:
                    return ToColor(b2_colorRoyalBlue);
                case RigidBodyType::Dynamic:
                    break;
            }
            if (massless) {
                return ToColor(b2_colorRed);
            }
            return ToColor(awake ? b2_colorPink : b2_colorGray);
        }

        /// Outlines the leaves of the shape of one collider. The engine makes no ScaledShape, so the scale of a leaf is not read
        class OutlineCollector final : public JPH::TransformedShapeCollector {
        public:
            OutlineCollector(PhysicsWireframe3D& wireframe, float unitsPerMeter, const Color& color) : _wireframe(wireframe), _unitsPerMeter(unitsPerMeter), _color(color) {}

            void AddHit(const JPH::TransformedShape& leaf) override {
                _position = JPH::Vec3(leaf.mShapePositionCOM);
                _rotation = leaf.mShapeRotation;
                const JPH::Shape& shape = *leaf.mShape;
                switch (shape.GetSubType()) {
                    case JPH::EShapeSubType::Sphere:
                        AddSphere(static_cast<const JPH::SphereShape&>(shape));
                        break;
                    case JPH::EShapeSubType::Box:
                        AddBox(static_cast<const JPH::BoxShape&>(shape));
                        break;
                    case JPH::EShapeSubType::Capsule:
                        AddCapsule(static_cast<const JPH::CapsuleShape&>(shape));
                        break;
                    case JPH::EShapeSubType::ConvexHull:
                        AddHull(static_cast<const JPH::ConvexHullShape&>(shape));
                        break;
                    case JPH::EShapeSubType::Mesh:
                        AddMesh(shape);
                        break;
                    default:  // an EmptyShape, which has no outline
                        break;
                }
            }

        private:
            /// A point of the leaf, measured from its centre of mass in metres, in scene units
            [[nodiscard]] Vec3 ToScene(JPH::Vec3Arg local) const {
                return ToVec3(_position + _rotation * local) * _unitsPerMeter;
            }

            /// @p direction of the leaf as it lies in the scene
            [[nodiscard]] Vec3 Turn(JPH::Vec3Arg direction) const {
                return ToVec3(_rotation * direction);
            }

            void AddSphere(const JPH::SphereShape& sphere) {
                const Vec3 center = ToScene(JPH::Vec3::sZero());
                const float radius = sphere.GetRadius() * _unitsPerMeter;
                const Vec3 x = Turn(JPH::Vec3::sAxisX());
                const Vec3 y = Turn(JPH::Vec3::sAxisY());
                const Vec3 z = Turn(JPH::Vec3::sAxisZ());
                _wireframe.AddCircle(center, x, y, radius, _color);
                _wireframe.AddCircle(center, y, z, radius, _color);
                _wireframe.AddCircle(center, z, x, radius, _color);
            }

            void AddBox(const JPH::BoxShape& box) {
                const JPH::Vec3 half = box.GetHalfExtent();
                _wireframe.AddBox(ToScene(JPH::Vec3::sZero()), Turn(JPH::Vec3::sAxisX()) * (half.GetX() * _unitsPerMeter), Turn(JPH::Vec3::sAxisY()) * (half.GetY() * _unitsPerMeter),
                                  Turn(JPH::Vec3::sAxisZ()) * (half.GetZ() * _unitsPerMeter), _color);
            }

            /// A ring at each end of the segment, four lines between them and two arcs over each end. Jolt's capsule stands along its Y
            void AddCapsule(const JPH::CapsuleShape& capsule) {
                const float half = capsule.GetHalfHeightOfCylinder();
                const Vec3 top = ToScene(JPH::Vec3(0.0f, half, 0.0f));
                const Vec3 bottom = ToScene(JPH::Vec3(0.0f, -half, 0.0f));
                const float radius = capsule.GetRadius() * _unitsPerMeter;
                const Vec3 x = Turn(JPH::Vec3::sAxisX());
                const Vec3 y = Turn(JPH::Vec3::sAxisY());
                const Vec3 z = Turn(JPH::Vec3::sAxisZ());
                _wireframe.AddCircle(top, z, x, radius, _color);
                _wireframe.AddCircle(bottom, z, x, radius, _color);
                for (const Vec3& side : {x, -x, z, -z}) {
                    _wireframe.AddLine(top + side * radius, bottom + side * radius, _color);
                }
                for (const Vec3& side : {x, z}) {
                    _wireframe.AddArc(top, side, y, radius, std::numbers::pi_v<float>, _color);
                    _wireframe.AddArc(bottom, side, -y, radius, std::numbers::pi_v<float>, _color);
                }
            }

            /// The edges of the faces, each once: the faces wind the same way, so two that share an edge run along it in opposite directions
            void AddHull(const JPH::ConvexHullShape& hull) {
                JPH::uint corners[JPH::ConvexHullShape::cMaxPointsInHull];
                for (JPH::uint face = 0; face < hull.GetNumFaces(); ++face) {
                    const JPH::uint count = eastl::min(hull.GetFaceVertices(face, JPH::ConvexHullShape::cMaxPointsInHull, corners), static_cast<JPH::uint>(JPH::ConvexHullShape::cMaxPointsInHull));
                    for (JPH::uint i = 0; i < count; ++i) {
                        const JPH::uint from = corners[i];
                        const JPH::uint to = corners[(i + 1) % count];
                        if (from < to) {
                            _wireframe.AddLine(ToScene(hull.GetPoint(from)), ToScene(hull.GetPoint(to)), _color);
                        }
                    }
                }
            }

            /// The edges of every triangle
            void AddMesh(const JPH::Shape& mesh) {
                constexpr int kTriangles = JPH::Shape::cGetTrianglesMinTrianglesRequested;
                JPH::Shape::GetTrianglesContext context;
                mesh.GetTrianglesStart(context, JPH::AABox::sBiggest(), _position, _rotation, JPH::Vec3::sReplicate(1.0f));
                JPH::Float3 vertices[3 * kTriangles];
                for (int count = mesh.GetTrianglesNext(context, kTriangles, vertices); count > 0; count = mesh.GetTrianglesNext(context, kTriangles, vertices)) {
                    for (int triangle = 0; triangle < count; ++triangle) {
                        const JPH::Float3* const corner = vertices + static_cast<ptrdiff_t>(3 * triangle);
                        const Vec3 a = ToVec3(JPH::Vec3(corner[0])) * _unitsPerMeter;
                        const Vec3 b = ToVec3(JPH::Vec3(corner[1])) * _unitsPerMeter;
                        const Vec3 c = ToVec3(JPH::Vec3(corner[2])) * _unitsPerMeter;
                        _wireframe.AddLine(a, b, _color);
                        _wireframe.AddLine(b, c, _color);
                        _wireframe.AddLine(c, a, _color);
                    }
                }
            }

            PhysicsWireframe3D& _wireframe;
            float _unitsPerMeter = 1.0f;
            Color _color;
            JPH::Vec3 _position = JPH::Vec3::sZero();  // of the centre of mass of the leaf, in metres
            JPH::Quat _rotation = JPH::Quat::sIdentity();
        };

        /// Outlines @p shape of a body at @p pose, which places the shape from the body's origin and not from its centre of mass
        void AddShape(PhysicsWireframe3D& wireframe, const JPH::Shape& shape, const BodyPose3D& pose, float unitsPerMeter, const Color& color) {
            OutlineCollector collector(wireframe, unitsPerMeter, color);
            shape.CollectTransformedShapes(JPH::AABox::sBiggest(), pose.position + pose.rotation * shape.GetCenterOfMass(), pose.rotation, JPH::Vec3::sReplicate(1.0f), JPH::SubShapeIDCreator(),
                                           collector, JPH::ShapeFilter());
        }

        /// The Jolt body of @p record that is in the simulation; null for none, so for a disabled one
        const JPH::Body* FindAddedBody(const PhysicsWorld3DState& state, const PhysicsBodyRecord3D& record) {
            if (record.body.IsInvalid()) {
                return nullptr;
            }
            const JPH::Body* const body = state.world.GetSystem().GetBodyLockInterfaceNoLock().TryGetBody(record.body);
            return body != nullptr && body->IsInBroadPhase() ? body : nullptr;
        }

        void CollectWorldShapes(PhysicsWorld3DState& state) {
            for (const PhysicsColliderRecord3D& record : state.colliders.GetAll()) {
                const ColliderComponent* const collider = record.component;
                const JPH::Shape* const shape = record.shape != nullptr ? record.shape.GetPtr() : record.sensorShape.GetPtr();
                if (collider == nullptr || shape == nullptr || !collider->IsEnabled()) {
                    continue;
                }
                // Asked of the tree: the owner the record remembers may have left since the last step
                const SceneNode* const node = FindBodyNode(collider->GetNode());
                if (node == nullptr) {
                    continue;
                }
                const PhysicsBodyRecord3D& owner = state.bodies.Get(*FindBodyComponent(*node));
                const JPH::Body* const body = FindAddedBody(state, owner);
                if (body == nullptr) {
                    continue;
                }
                const Color color = ShapeColor(owner.applied.bodyType, record.sensorShape != nullptr, body->IsActive(), owner.massless);
                AddShape(state.debugWireframe, *shape, {JPH::Vec3(body->GetPosition()), body->GetRotation()}, state.built.unitsPerMeter, color);
            }
        }

        void CollectWorldBounds(PhysicsWorld3DState& state) {
            for (const PhysicsBodyRecord3D& record : state.bodies.GetAll()) {
                if (const JPH::Body* const body = FindAddedBody(state, record)) {
                    const JPH::AABox& bounds = body->GetWorldSpaceBounds();
                    state.debugWireframe.AddBounds(ToVec3(bounds.mMin) * state.built.unitsPerMeter, ToVec3(bounds.mMax) * state.built.unitsPerMeter, ToColor(b2_colorGold));
                }
            }
        }

        void CollectWorldContacts(PhysicsWorld3DState& state) {
            const float length = kContactNormalMetres * state.built.unitsPerMeter;
            for (const PhysicsTouch3D& touch : state.touching) {
                state.debugWireframe.AddLine(touch.point, touch.point + touch.normal * length, ToColor(b2_colorDimGray));
                state.debugWireframe.AddPoint(touch.point, kContactPointPixels, ToColor(b2_colorBlue));
            }
        }

        /// Makes the preview shape of @p record anew where what it was made for is no longer so; true when that asked for a model
        bool UpdatePreview(PhysicsWorld3DState& state, PhysicsColliderRecord3D& record, const ColliderPlacement3D& placement) {
            const ColliderComponent& collider = *record.component;
            PhysicsColliderPreview3D& preview = record.preview;
            const PoolString modelPath = collider.GetModelPath(collider.GetNode());
            if (!preview.stale && modelPath == preview.modelPath && placement == preview.placement) {
                return false;
            }
            // A file that does not load is not kept by the resource manager and is logged at each try, so only a new path tries it again
            if (modelPath != preview.modelPath || (preview.stale && preview.model)) {
                preview.model = LoadColliderModel3D(modelPath);
            }
            preview.stale = false;
            preview.placement = placement;
            preview.modelPath = modelPath;
            preview.shape = nullptr;
            ComponentProblems problems;  // content_validate and the step tell of them
            if (!CheckOffset(collider.GetOffset(), problems)) {
                return false;
            }
            ColliderShapeBuilder3D builder(placement, collider.GetDensity());
            if (!modelPath.Empty()) {
                builder.SetModel(preview.model, modelPath, state.previewShapes);
            }
            collider.BuildShape(builder);
            preview.shape = builder.GetShape();
            return !modelPath.Empty();
        }

        /// The outlines of the colliders where a build would put their shapes. Reads the components alone: nothing a step reads changes, and nothing is logged
        void CollectColliders(PhysicsWorld3DState& state) {
            JoltRuntime::EnsureTypes();
            ComponentProblems ignored;  // content_validate and the step tell of them
            const float unitsPerMeter = CheckWorld3DValues(*state.worlds.front(), ignored).unitsPerMeter;
            bool askedForModel = false;
            for (PhysicsColliderRecord3D& record : state.colliders.GetAll()) {
                const ColliderComponent* const collider = record.component;
                if (collider == nullptr || !collider->IsEnabled()) {
                    continue;
                }
                const SceneNode* const bodyNode = FindBodyNode(collider->GetNode());
                if (bodyNode == nullptr) {
                    continue;
                }
                const RigidBodyComponent& body = *FindBodyComponent(*bodyNode);
                const bool dynamic = body.GetBodyType() == RigidBodyType::Dynamic;
                const Optional<PhysicsBodyPlace3D> placed = body.IsEnabled() ? PlaceBodyWithoutWorld3D(*bodyNode, dynamic, unitsPerMeter) : Optional<PhysicsBodyPlace3D>{};
                if (!placed) {
                    continue;
                }
                Optional<ColliderPlacement3D> placement = PlaceCollider3D(*bodyNode, placed->above, collider->GetNode(), collider->GetOffset(), unitsPerMeter);
                if (!placement) {
                    continue;
                }
                placement->onDynamicBody = dynamic;
                askedForModel = UpdatePreview(state, record, *placement) || askedForModel;
                if (record.preview.shape != nullptr) {
                    // Nothing sleeps without a world, and what has no mass is not known yet
                    AddShape(state.debugWireframe, *record.preview.shape, placed->pose, unitsPerMeter, ShapeColor(body.GetBodyType(), collider->IsSensor(), true, false));
                }
            }
            if (!askedForModel) {
                return;
            }
            // The cache drops what nobody asked for, as after a sync: a cook that an unchanged shape came from stays
            for (const PhysicsColliderRecord3D& record : state.colliders.GetAll()) {
                if (record.component != nullptr && record.preview.model) {
                    state.previewShapes.Keep(*record.preview.model, record.preview.placement.MetresPerUnit());
                }
            }
            state.previewShapes.Prune();
        }

    }  // namespace

    void DrawPhysicsDebug3D(PhysicsWorld3DState& state, const Scene& scene, const PhysicsDebugDrawOptions& options, IRenderer& renderer) {
        const bool built = state.world.IsBuilt();
        if (!options.shapes && !(built && (options.bounds || options.contacts))) {
            return;
        }
        if (FindWorldKind(&scene) != PhysicsWorldKind::ThreeD) {
            return;
        }
        const SceneSpatialSystem* const spatial = scene.FindSystem<SceneSpatialSystem>();
        const Optional<Camera3D> camera = spatial != nullptr ? spatial->FindViewCamera() : Optional<Camera3D>{};
        if (!camera) {
            return;
        }
        BE_PROFILE_SCOPE("DrawPhysicsDebug3D");
        state.debugWireframe.Begin(*camera, {renderer.GetOutputWidth(), renderer.GetOutputHeight()}, renderer.GetViewTransform());
        if (!built) {
            CollectColliders(state);
        } else {
            if (options.shapes) {
                CollectWorldShapes(state);
            }
            if (options.bounds) {
                CollectWorldBounds(state);
            }
            if (options.contacts) {
                CollectWorldContacts(state);
            }
        }
        const Span<const int> indices = state.debugWireframe.GetIndices();
        if (indices.empty()) {
            return;
        }
        const ScopedRenderCountersPause pause(renderer);
        renderer.DrawGeometry(nullptr, state.debugWireframe.GetVertices(), indices, 0.0f, 0.0f);
    }

    void ReleasePhysicsDebugPreview3D(PhysicsWorld3DState& state) {
        for (PhysicsColliderRecord3D& record : state.colliders.GetAll()) {
            record.preview = {};
        }
        state.previewShapes = {};
    }

}  // namespace BECore
