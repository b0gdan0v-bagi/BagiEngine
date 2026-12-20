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
#include <Physics/Components/JointComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/RopeComponent.h>
#include <Physics/Internal/PhysicsDebugStyle.h>
#include <Physics/Jolt/PhysicsColliderShapes3D.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>
#include <Physics/PhysicsDebugDraw.h>
#include <box2d/constants.h>
#include <box2d/types.h>
#include <numbers>

namespace BECore {

    namespace {

        // A contact as Box2D's draw shows one that lasts: the size of its point and the length of its normal
        constexpr float kContactPointPixels = 5.0f;
        constexpr float kContactNormalMetres = 0.3f;

        // The joints as Box2D's draw shows them at a draw scale of 1
        constexpr float kHingeRadiusMetres = 0.25f;     // of the circle, of the arms and of the axis to each side
        constexpr float kSliderTickMetres = 0.25f;      // to each side of an end of the limit
        constexpr float kSliderAxisMetres = 1.0f;       // to each side of the anchor of a slider with no limit
        constexpr float kDistanceTickMetres = 0.05f;    // to each side of a bound
        constexpr float kWeldHalfLongMetres = 0.25f;    // of the box of a weld along the X of its frame
        constexpr float kWeldHalfShortMetres = 0.125f;  // and along Y and Z
        constexpr float kAnchorPointPixels = 5.0f;
        constexpr float kRopePinPixels = 7.0f;
        /// The square of what is left of the X axis across a hinge axis that lies along it
        constexpr float kAlongAxisSquared = 1.0e-6f;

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

        /// The game moves a character as it moves a kinematic body
        Color CharacterColor() {
            return ShapeColor(RigidBodyType::Kinematic, false, true, false);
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

        /// The body @p id names while it is in the simulation; null for none, so for a disabled one
        const JPH::Body* FindAddedBody(const PhysicsWorld3DState& state, const JPH::BodyID& id) {
            if (id.IsInvalid()) {
                return nullptr;
            }
            const JPH::Body* const body = state.world.GetSystem().GetBodyLockInterfaceNoLock().TryGetBody(id);
            return body != nullptr && body->IsInBroadPhase() ? body : nullptr;
        }

        void CollectWorldShapes(PhysicsWorld3DState& state) {
            for (const PhysicsColliderRecord3D& record : state.colliders.GetAll()) {
                const ColliderComponent* const collider = record.component;
                const JPH::Shape* const shape = record.shape != nullptr ? record.shape.GetPtr() : record.sensorShape.GetPtr();
                if (collider == nullptr || shape == nullptr || !collider->IsEnabled() || record.character != nullptr) {
                    continue;
                }
                // Asked of the tree: the owner the record remembers may have left since the last step
                const SceneNode* const node = FindBodyNode(collider->GetNode());
                if (node == nullptr) {
                    continue;
                }
                const PhysicsBodyRecord3D& owner = state.bodies.Get(*FindBodyComponent(*node));
                const JPH::Body* const body = FindAddedBody(state, owner.body);
                if (body == nullptr) {
                    continue;
                }
                const Color color = ShapeColor(owner.applied.bodyType, record.sensorShape != nullptr, body->IsActive(), owner.massless);
                AddShape(state.debugWireframe, *shape, {JPH::Vec3(body->GetPosition()), body->GetRotation()}, state.built.unitsPerMeter, color);
            }
            for (const PhysicsCharacterRecord3D& record : state.characters.GetAll()) {
                if (record.character == nullptr) {
                    continue;
                }
                const JPH::CharacterVirtual& character = *record.character;
                // Jolt holds the shape its padding above the position; asked of the character, one with no body of its own is outlined too
                const JPH::Vec3 position = JPH::Vec3(character.GetPosition()) + character.GetUp() * character.GetCharacterPadding();
                AddShape(state.debugWireframe, *record.shape, {position, character.GetRotation()}, state.built.unitsPerMeter, CharacterColor());
            }
        }

        void AddBodyBounds(PhysicsWorld3DState& state, const JPH::BodyID& id) {
            if (const JPH::Body* const body = FindAddedBody(state, id)) {
                const JPH::AABox& bounds = body->GetWorldSpaceBounds();
                state.debugWireframe.AddBounds(ToVec3(bounds.mMin) * state.built.unitsPerMeter, ToVec3(bounds.mMax) * state.built.unitsPerMeter, ToColor(b2_colorGold));
            }
        }

        void CollectWorldBounds(PhysicsWorld3DState& state) {
            for (const PhysicsBodyRecord3D& record : state.bodies.GetAll()) {
                AddBodyBounds(state, record.body);
            }
            for (const PhysicsCharacterRecord3D& record : state.characters.GetAll()) {
                if (record.character != nullptr) {
                    AddBodyBounds(state, record.character->GetInnerBodyID());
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

        /// A joint that is made, as it holds its two bodies now. Places are in scene units
        struct DrawnJoint {
            const PhysicsJointRecord3D& record;
            const JPH::Body& bodyA;
            const JPH::Body& bodyB;
            Vec3 a;           // the anchor of body A
            Vec3 b;           // and of body B
            JPH::Quat turnA;  // of body A
            JPH::Quat turnB;  // what turnA is while the two are turned against each other as at the zero of the joint
        };

        /// The point @p fromCentre of @p body, given from its centre of mass in metres, in scene units
        Vec3 ToScenePoint(const JPH::Body& body, JPH::Vec3Arg fromCentre, float unitsPerMeter) {
            return ToVec3(JPH::Vec3(body.GetCenterOfMassPosition()) + body.GetRotation() * fromCentre) * unitsPerMeter;
        }

        /// Two ticks through @p center, each reaching its argument to both sides
        void AddCross(PhysicsWireframe3D& wireframe, const Vec3& center, const Vec3& first, const Vec3& second, const Color& color) {
            wireframe.AddLine(center - first, center + first, color);
            wireframe.AddLine(center - second, center + second, color);
        }

        void AddAnchors(PhysicsWireframe3D& wireframe, const DrawnJoint& joint, b2HexColor colorA, b2HexColor colorB) {
            wireframe.AddPoint(joint.a, kAnchorPointPixels, ToColor(colorA));
            wireframe.AddPoint(joint.b, kAnchorPointPixels, ToColor(colorB));
        }

        void AddHinge(PhysicsWireframe3D& wireframe, const DrawnJoint& joint, float unitsPerMeter) {
            const float radius = kHingeRadiusMetres * unitsPerMeter;
            const JPH::Vec3 axis = joint.record.made->axis;
            // The arm the angles are counted from, in body A
            JPH::Vec3 zero = JPH::Vec3::sAxisX() - axis * axis.GetX();
            if (zero.LengthSq() < kAlongAxisSquared) {
                zero = JPH::Vec3::sAxisY() - axis * axis.GetY();
            }
            zero = zero.Normalized();
            const Vec3 alongAxis = ToVec3(joint.turnA * axis) * radius;
            const Vec3 zeroA = ToVec3(joint.turnA * zero);
            wireframe.AddLine(joint.a, joint.b, ToColor(b2_colorGold));
            wireframe.AddLine(joint.a - alongAxis, joint.a + alongAxis, ToColor(b2_colorGray));
            wireframe.AddCircle(joint.b, zeroA, ToVec3(joint.turnA * axis.Cross(zero)), radius, ToColor(b2_colorGray));
            wireframe.AddLine(joint.a, joint.a + zeroA * radius, ToColor(b2_colorGray));
            wireframe.AddLine(joint.b, joint.b + ToVec3(joint.turnB * zero) * radius, ToColor(b2_colorBlue));
            const PhysicsJointValues& values = joint.record.values;
            if (values.enableLimit) {
                const auto armAt = [&](float angle) { return joint.b + ToVec3(joint.turnA * (JPH::Quat::sRotation(axis, angle) * zero)) * radius; };
                wireframe.AddLine(joint.b, armAt(values.lower), ToColor(b2_colorGreen));
                wireframe.AddLine(joint.b, armAt(values.upper), ToColor(b2_colorRed));
            }
            AddAnchors(wireframe, joint, b2_colorGold, b2_colorGold);
        }

        void AddSlider(PhysicsWireframe3D& wireframe, const DrawnJoint& joint, float unitsPerMeter) {
            const JPH::Vec3 axis = joint.turnA * joint.record.made->axis;
            const Vec3 metre = ToVec3(axis) * unitsPerMeter;  // along the axis
            wireframe.AddLine(joint.a, joint.b, ToColor(b2_colorDimGray));
            const PhysicsJointValues& values = joint.record.values;
            if (values.enableLimit) {
                const Vec3 lower = joint.a + metre * values.lower;
                const Vec3 upper = joint.a + metre * values.upper;
                const JPH::Vec3 across = axis.GetNormalizedPerpendicular();
                const Vec3 first = ToVec3(across) * (kSliderTickMetres * unitsPerMeter);
                const Vec3 second = ToVec3(axis.Cross(across)) * (kSliderTickMetres * unitsPerMeter);
                wireframe.AddLine(lower, upper, ToColor(b2_colorGray));
                AddCross(wireframe, lower, first, second, ToColor(b2_colorGreen));
                AddCross(wireframe, upper, first, second, ToColor(b2_colorRed));
            } else {
                wireframe.AddLine(joint.a - metre * kSliderAxisMetres, joint.a + metre * kSliderAxisMetres, ToColor(b2_colorGray));
            }
            AddAnchors(wireframe, joint, b2_colorGray, b2_colorBlue);
        }

        void AddDistance(PhysicsWireframe3D& wireframe, const DrawnJoint& joint, float unitsPerMeter) {
            const JPH::Vec3 between = ToJolt(joint.b - joint.a);
            const float apart = between.Length();
            // Anchors that meet point no way
            if ((joint.record.made->parts & PhysicsJointParts3D::kLimit) != 0 && apart > B2_LINEAR_SLOP * unitsPerMeter) {
                const PhysicsJointValues& values = joint.record.values;
                const JPH::Vec3 along = between / apart;
                const JPH::Vec3 across = along.GetNormalizedPerpendicular();
                const Vec3 first = ToVec3(across) * (kDistanceTickMetres * unitsPerMeter);
                const Vec3 second = ToVec3(along.Cross(across)) * (kDistanceTickMetres * unitsPerMeter);
                const Vec3 lower = joint.a + ToVec3(along) * (values.lower * unitsPerMeter);
                const Vec3 upper = joint.a + ToVec3(along) * (values.upper * unitsPerMeter);
                // A bound that was not written is the least or the most there is
                const bool hasLower = values.lower > B2_LINEAR_SLOP;
                const bool hasUpper = values.upper < PhysicsLimits::kMaxMetres;
                if (hasLower) {
                    AddCross(wireframe, lower, first, second, ToColor(b2_colorLightGreen));
                }
                if (hasUpper) {
                    AddCross(wireframe, upper, first, second, ToColor(b2_colorRed));
                }
                if (hasLower && hasUpper) {
                    wireframe.AddLine(lower, upper, ToColor(b2_colorGray));
                }
            }
            wireframe.AddLine(joint.a, joint.b, ToColor(b2_colorWhite));
            AddAnchors(wireframe, joint, b2_colorWhite, b2_colorWhite);
        }

        /// The box Box2D's draw puts at an anchor of a weld, turned as the frame of that body
        void AddWeldBox(PhysicsWireframe3D& wireframe, const Vec3& center, JPH::QuatArg turn, float unitsPerMeter, const Color& color) {
            wireframe.AddBox(center, ToVec3(turn * JPH::Vec3::sAxisX()) * (kWeldHalfLongMetres * unitsPerMeter), ToVec3(turn * JPH::Vec3::sAxisY()) * (kWeldHalfShortMetres * unitsPerMeter),
                             ToVec3(turn * JPH::Vec3::sAxisZ()) * (kWeldHalfShortMetres * unitsPerMeter), color);
        }

        void AddWeld(PhysicsWireframe3D& wireframe, const DrawnJoint& joint, float unitsPerMeter) {
            const Color colorA = ToColor(b2_colorDarkOrange);
            const Color colorB = ToColor(b2_colorDarkCyan);
            AddWeldBox(wireframe, joint.a, joint.turnA, unitsPerMeter, colorA);
            AddWeldBox(wireframe, joint.b, joint.turnB, unitsPerMeter, colorB);
            // The anchors of a weld meet, so what it holds together shows by the way to the origin of each body
            wireframe.AddLine(ToVec3(JPH::Vec3(joint.bodyA.GetPosition())) * unitsPerMeter, joint.a, colorA);
            wireframe.AddLine(joint.b, ToVec3(JPH::Vec3(joint.bodyB.GetPosition())) * unitsPerMeter, colorB);
            AddAnchors(wireframe, joint, b2_colorDarkOrange, b2_colorDarkCyan);
        }

        /// The joints that are made between bodies of the simulation, from what their constraints were made of
        void CollectWorldJoints(PhysicsWorld3DState& state) {
            const float unitsPerMeter = state.built.unitsPerMeter;
            for (const PhysicsJointRecord3D& record : state.joints.GetAll()) {
                // A disabled joint keeps its constraints until the next step
                if (record.component == nullptr || !record.component->IsEnabled() || !record.made) {
                    continue;
                }
                const JPH::Body* const bodyA = FindAddedBody(state, record.bodyA);
                const JPH::Body* const bodyB = FindAddedBody(state, record.bodyB);
                if (bodyA == nullptr || bodyB == nullptr) {
                    continue;
                }
                const DrawnJoint joint{record,
                                       *bodyA,
                                       *bodyB,
                                       ToScenePoint(*bodyA, record.made->pointA, unitsPerMeter),
                                       ToScenePoint(*bodyB, record.made->pointB, unitsPerMeter),
                                       bodyA->GetRotation(),
                                       bodyB->GetRotation() * record.reference.Conjugated()};
                switch (record.values.kind) {
                    case PhysicsJointKind::Revolute:
                        AddHinge(state.debugWireframe, joint, unitsPerMeter);
                        break;
                    case PhysicsJointKind::Prismatic:
                        AddSlider(state.debugWireframe, joint, unitsPerMeter);
                        break;
                    case PhysicsJointKind::Distance:
                        AddDistance(state.debugWireframe, joint, unitsPerMeter);
                        break;
                    case PhysicsJointKind::Weld:
                        AddWeld(state.debugWireframe, joint, unitsPerMeter);
                        break;
                }
            }
        }

        /// A rope through @p particles: its segments, a ring of @p radius across it about each particle and a point on each pinned end
        void AddRope(PhysicsWireframe3D& wireframe, Span<const Vec3> particles, float radius, const Array<bool, 2>& pinned) {
            const Color color = ToColor(b2_colorViolet);
            const size_t last = particles.size() - 1;
            for (size_t i = 0; i <= last; ++i) {
                if (i < last) {
                    wireframe.AddLine(particles[i], particles[i + 1], color);
                }
                if (radius > 0.0f) {
                    const JPH::Vec3 along = ToJolt(particles[eastl::min(i + 1, last)] - particles[i > 0 ? i - 1 : 0]).NormalizedOr(JPH::Vec3::sAxisY());
                    const JPH::Vec3 across = along.GetNormalizedPerpendicular();
                    wireframe.AddCircle(particles[i], ToVec3(across), ToVec3(along.Cross(across)), radius, color);
                }
            }
            if (pinned[0]) {
                wireframe.AddPoint(particles.front(), kRopePinPixels, ToColor(b2_colorYellow));
            }
            if (pinned[1]) {
                wireframe.AddPoint(particles.back(), kRopePinPixels, ToColor(b2_colorYellow));
            }
        }

        void CollectWorldRopes(PhysicsWorld3DState& state) {
            for (const PhysicsRopeRecord3D& record : state.ropes.GetAll()) {
                if (record.component != nullptr && record.component->IsEnabled() && !record.particles.empty()) {
                    AddRope(state.debugWireframe, {record.particles.data(), record.particles.size()}, record.values.radius * state.built.unitsPerMeter, record.pinned);
                }
            }
        }

        /// The ropes as a first step would lay them between their targets
        void CollectRopePreviews(PhysicsWorld3DState& state, SceneNode& root, const PhysicsWorld3DValues& world) {
            PhysicsRopePreview3D& preview = state.ropePreview;
            for (const PhysicsRopeRecord3D& record : state.ropes.GetAll()) {
                if (record.component != nullptr && record.component->IsEnabled() && PreviewPhysicsRope3D(state, root, *record.component, world, preview)) {
                    AddRope(state.debugWireframe, {preview.particles.data(), preview.particles.size()}, preview.radius, preview.pinned);
                }
            }
        }

        /// The outlines of the colliders where a build would put their shapes. Reads the components alone: nothing a step reads changes, and nothing is logged
        void CollectColliders(PhysicsWorld3DState& state, float unitsPerMeter) {
            for (PhysicsColliderRecord3D& record : state.colliders.GetAll()) {
                if (const Optional<PhysicsPlacedShape3D> placed = PlaceColliderShape3D(state, record, unitsPerMeter)) {
                    // Nothing sleeps without a world, and what has no mass is not known yet
                    const Color color = placed->body != nullptr ? ShapeColor(placed->body->GetBodyType(), record.component->IsSensor(), true, false) : CharacterColor();
                    AddShape(state.debugWireframe, *placed->shape, placed->pose, unitsPerMeter, color);
                }
            }
            PrunePhysicsPreview3D(state);
        }

    }  // namespace

    void DrawPhysicsDebug3D(PhysicsWorld3DState& state, Scene& scene, const PhysicsDebugDrawOptions& options, IRenderer& renderer) {
        const bool built = state.world.IsBuilt();
        if (!options.shapes && !(built && (options.bounds || options.contacts || options.joints))) {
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
            ComponentProblems ignored;  // content_validate and the step tell of them
            const PhysicsWorld3DValues world = CheckWorld3DValues(*state.worlds.front(), ignored);
            CollectColliders(state, world.unitsPerMeter);
            CollectRopePreviews(state, scene.GetRootNode(), world);
        } else {
            if (options.shapes) {
                CollectWorldShapes(state);
                CollectWorldRopes(state);
            }
            if (options.bounds) {
                CollectWorldBounds(state);
            }
            if (options.contacts) {
                CollectWorldContacts(state);
            }
            if (options.joints) {
                CollectWorldJoints(state);
            }
        }
        const Span<const int> indices = state.debugWireframe.GetIndices();
        if (indices.empty()) {
            return;
        }
        const ScopedRenderCountersPause pause(renderer);
        renderer.DrawGeometry(nullptr, state.debugWireframe.GetVertices(), indices, 0.0f, 0.0f);
    }

}  // namespace BECore
