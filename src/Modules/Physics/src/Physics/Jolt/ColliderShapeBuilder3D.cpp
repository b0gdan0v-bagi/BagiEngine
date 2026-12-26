#include "ColliderShapeBuilder3D.h"

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/MutableCompoundShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
// clang-format on
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Internal/PhysicsRules.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr float kHalfRoot = 0.70710678f;

        /// How far Jolt's compressed samples of a height field may be off those the ground is drawn with
        constexpr float kMaxHeightErrorMetres = 0.002f;

        /// The turn that takes Jolt's capsule, which stands along Y, onto @p axis
        JPH::Quat CapsuleTurn(CapsuleAxis axis) {
            switch (axis) {
                case CapsuleAxis::X:
                    return {0.0f, 0.0f, -kHalfRoot, kHalfRoot};
                case CapsuleAxis::Z:
                    return {kHalfRoot, 0.0f, 0.0f, kHalfRoot};
                default:
                    return JPH::Quat::sIdentity();
            }
        }

        String TooSmall(StringView field, StringView shape, float metres) {
            return Format("'{}' gives a {} of {} m, and the least Jolt holds here is {} m: no shape is made", field, shape, metres, PhysicsLimits::kMinShapeMetres);
        }

        /// True where @p centre of a body and what reaches @p extent metres from it are near enough and numbers
        bool IsNear(JPH::Vec3Arg centre, float extent) {
            // Written so that a number that is not one fails the test
            return std::abs(centre.GetX()) + extent <= PhysicsLimits::kMaxMetres && std::abs(centre.GetY()) + extent <= PhysicsLimits::kMaxMetres &&
                   std::abs(centre.GetZ()) + extent <= PhysicsLimits::kMaxMetres;
        }

        String OutOfReach(StringView field) {
            return Format("with this '{}', the offset and the scales the shape reaches farther than {} m from its body, or is not a number: no shape is made", field, PhysicsLimits::kMaxMetres);
        }

    }  // namespace

    bool ColliderPlacement3D::operator==(const ColliderPlacement3D& other) const {
        return hasBox == other.hasBox && onDynamicBody == other.onDynamicBody && onKinematicBody == other.onKinematicBody && unitsPerMeter == other.unitsPerMeter && bodyScale == other.bodyScale &&
               boxSize == other.boxSize && offset == other.offset && node == other.node && bodyTurn == other.bodyTurn;
    }

    JPH::Vec3 ColliderPlacement3D::Centre() const {
        return node.Apply(JPH::Vec3(offset.x, offset.y, offset.z)) * (bodyScale / unitsPerMeter);
    }

    Optional<ColliderPlacement3D> PlaceCollider3D(const SceneNode& bodyNode, const PhysicsFrame3D& aboveBody, const SceneNode& node, const Vec3& offset, float unitsPerMeter) {
        const Optional<float> bodyOwnScale = FindEvenScale3D(bodyNode);
        const Optional<PhysicsFrame3D> into = ComposeInto3D(bodyNode, node);
        if (!bodyOwnScale || !into) {
            return {};
        }
        ColliderPlacement3D placement;
        if (const RectComponent* const rect = node.FindRect()) {
            placement.hasBox = true;
            placement.boxSize = rect->GetSize();
        }
        placement.offset = offset;
        placement.node = *into;
        placement.bodyScale = aboveBody.scale * *bodyOwnScale;
        placement.unitsPerMeter = unitsPerMeter;
        return placement;
    }

    ColliderGround3D ReadColliderGround3D(const ColliderComponent& collider) {
        const TerrainComponent* const terrain = collider.FindTerrain(collider.GetNode());
        if (terrain == nullptr) {
            return {};
        }
        return {IntrusivePtr<const TerrainComponent>(terrain), terrain->GetRevision(), terrain->IsEnabled()};
    }

    void PlaceOnGround3D(ColliderPlacement3D& placement, const ColliderGround3D& ground, RigidBodyType type, const JPH::Quat& bodyTurn) {
        if (ground.terrain != nullptr) {
            placement.onKinematicBody = type == RigidBodyType::Kinematic;
            placement.bodyTurn = bodyTurn;
        }
    }

    void ReportUnevenPlacement3D(ComponentProblems& problems) {
        problems.Add(ContentSeverity::Error, {}, "a scale from the collider up to the body, the body's own included, is not even and positive: no shape is made");
    }

    void ReportFlatShape3D(ComponentProblems& problems) {
        problems.Add(ContentSeverity::Error, {}, "a 2D shape: this scene has a 3D world, which makes no shape of it");
    }

    void ColliderShapeBuilder3D::Refuse(StringView field, FunctionRef<String()> message) {
        _asked = true;
        if (_problems != nullptr) {
            _problems->Add(ContentSeverity::Error, field, message());
        }
    }

    void ColliderShapeBuilder3D::RefuseUnfitted(StringView field) {
        Refuse(field, [&] { return Format("'{}' of 0 fits the box of the node, which has no RectComponent: no shape is made", field); });
    }

    bool ColliderShapeBuilder3D::IsWithinReach(float extent) const {
        return IsNear(_placement.Centre(), extent);
    }

    void ColliderShapeBuilder3D::Dress(JPH::Shape& shape) const {
        if (shape.GetType() == JPH::EShapeType::Convex) {
            static_cast<JPH::ConvexShape&>(shape).SetDensity(_density);
        }
        shape.SetUserData(_userData);
    }

    void ColliderShapeBuilder3D::Place(JPH::Ref<JPH::Shape> shape, const JPH::Quat& inner) {
        Dress(*shape);
        const JPH::Quat turn = (_placement.node.rotation * inner).Normalized();
        const JPH::Vec3 centre = _placement.Centre();
        if (centre == JPH::Vec3::sZero() && turn == JPH::Quat::sIdentity()) {
            _shape = shape.GetPtr();
        } else {
            _shape = new JPH::RotatedTranslatedShape(centre, turn, shape.GetPtr());
        }
    }

    void ColliderShapeBuilder3D::AddSphere(float radius) {
        _asked = true;
        const float metres = radius * _placement.MetresPerUnit();
        if (!std::isfinite(metres) || !IsWithinReach(metres)) {
            Refuse("radius", [] { return OutOfReach("radius"); });
        } else if (metres < PhysicsLimits::kMinShapeMetres) {
            Refuse("radius", [&] { return TooSmall("radius", "sphere radius", metres); });
        } else {
            Place(new JPH::SphereShape(metres), JPH::Quat::sIdentity());
        }
    }

    void ColliderShapeBuilder3D::AddBox(Vec3 size) {
        _asked = true;
        const float metresPerUnit = _placement.MetresPerUnit();
        const JPH::Vec3 half(0.5f * std::abs(size.x) * metresPerUnit, 0.5f * std::abs(size.y) * metresPerUnit, 0.5f * std::abs(size.z) * metresPerUnit);
        const float least = half.ReduceMin();
        const float reach = half.GetX() + half.GetY() + half.GetZ();
        if (!std::isfinite(reach) || !IsWithinReach(reach)) {
            Refuse("size", [] { return OutOfReach("size"); });
        } else if (least < PhysicsLimits::kMinShapeMetres) {
            Refuse("size", [&] { return TooSmall("size", "half side", least); });
        } else {
            Place(new JPH::BoxShape(half), JPH::Quat::sIdentity());
        }
    }

    void ColliderShapeBuilder3D::AddCapsule(float radius, float height, CapsuleAxis axis) {
        _asked = true;
        if (height < 0.0f) {
            Refuse("height", [&] { return Format("'height' is {}, below 0: no shape is made", height); });
            return;
        }
        const float metresPerUnit = _placement.MetresPerUnit();
        const float round = radius * metresPerUnit;
        const float half = 0.5f * height * metresPerUnit - round;
        if (!std::isfinite(round) || !std::isfinite(half) || !IsWithinReach(round + eastl::max(half, 0.0f))) {
            Refuse("height", [] { return OutOfReach("height"); });
        } else if (round < PhysicsLimits::kMinShapeMetres) {
            Refuse("radius", [&] { return TooSmall("radius", "capsule radius", round); });
        } else if (half < PhysicsLimits::kMinShapeMetres) {
            // No segment is left between the round ends
            Place(new JPH::SphereShape(round), JPH::Quat::sIdentity());
        } else {
            Place(new JPH::CapsuleShape(half, round), CapsuleTurn(axis));
        }
    }

    IntrusivePtr<ModelResource> LoadColliderModel3D(PoolString path) {
        if (path.Empty()) {
            return {};
        }
        // The loader or the resource manager logs why a model does not load
        const ResourceHandle<ModelResource> handle = CoreManager::GetResourceManager().Load<ModelResource>(path.ToStringView());
        return handle && handle->GetState() == ResourceState::Loaded ? handle.GetPtr() : IntrusivePtr<ModelResource>();
    }

    void ColliderShapeBuilder3D::AddModelShape(ModelShapeKind3D kind) {
        _asked = true;
        if (!_model) {
            Refuse("model", [&] {
                return _modelPath.Empty() ? String("'model' is empty and the node has no ModelRendererComponent that names one: no shape is made")
                                          : Format("the model '{}' does not load: no shape is made", _modelPath.CStr());
            });
            return;
        }
        ModelShapeCache3D::Result cooked = _cache->Find(_model, kind, _placement.MetresPerUnit(), [this](JPH::Shape& leaf) { Dress(leaf); });
        if (!cooked) {
            Refuse("model", [&] { return Format("'{}': {}: no shape is made", _modelPath.CStr(), cooked.error()); });
            return;
        }
        const JPH::AABox bounds = (*cooked)->GetLocalBounds();
        const float extent = JPH::Vec3::sMax(bounds.mMin.Abs(), bounds.mMax.Abs()).Length();
        if (!std::isfinite(extent) || !IsWithinReach(extent)) {
            Refuse("model", [] { return OutOfReach("model"); });
            return;
        }
        _madeOfParts = (*cooked)->GetType() == JPH::EShapeType::Compound;
        Place(*cooked, JPH::Quat::sIdentity());
    }

    void ColliderShapeBuilder3D::AddConvexHull() {
        AddModelShape(ModelShapeKind3D::Hull);
    }

    void ColliderShapeBuilder3D::AddMesh() {
        if (_placement.onDynamicBody) {
            Refuse({}, [] { return String("a mesh has no mass, so a dynamic body cannot take it: give the body a Static or Kinematic type, or use a ConvexHullColliderComponent: no shape is made"); });
            return;
        }
        AddModelShape(ModelShapeKind3D::Mesh);
    }

    void ColliderShapeBuilder3D::RefuseMeshSensor() {
        Refuse("sensor", [] { return String("a mesh has no inside, so a sensor of it cannot be told what is in it: no shape is made"); });
    }

    void ColliderShapeBuilder3D::AddHeightField(const TerrainComponent* terrain) {
        _asked = true;
        if (terrain == nullptr) {
            Refuse({}, [] { return String("the node has no TerrainComponent to take the ground from: no shape is made"); });
            return;
        }
        if (_placement.onDynamicBody || _placement.onKinematicBody) {
            Refuse({}, [] { return String("a terrain takes a Static body only: no shape is made"); });
            return;
        }
        const HeightField& field = terrain->GetHeightField();
        if (!terrain->IsEnabled() || field.IsEmpty()) {
            return;
        }
        const float metresPerUnit = 1.0f / _placement.unitsPerMeter;
        const uint32_t side = field.Side();
        const Vec2 spacing = field.Spacing();
        float highest = 0.0f;
        for (const float height : field.Samples()) {
            highest = eastl::max(highest, std::abs(height));
        }
        // The node's position alone: the offset and the scale of the node's own are not read
        const JPH::Vec3 centre = _placement.node.position * (_placement.bodyScale * metresPerUnit);
        const float extent = JPH::Vec3(0.5f * field.Size().x, highest, 0.5f * field.Size().y).Length() * metresPerUnit;
        if (!std::isfinite(extent) || !IsNear(centre, extent)) {
            Refuse({}, [] { return Format("the terrain reaches farther than {} m from its body, or is not a number: no shape is made", PhysicsLimits::kMaxMetres); });
            return;
        }
        if (eastl::min(spacing.x, spacing.y) * metresPerUnit < PhysicsLimits::kMinShapeMetres) {
            Refuse({}, [] { return Format("the samples of the terrain are nearer than {} m to each other: no shape is made", PhysicsLimits::kMinShapeMetres); });
            return;
        }

        // Jolt takes whole blocks of 2 samples, and a side is odd: one row and one column of holes, which neither the offset nor the scale counts
        const uint32_t padded = side + 1;
        JPH::HeightFieldShapeSettings settings;
        settings.mSampleCount = padded;
        settings.mOffset = JPH::Vec3(-0.5f * field.Size().x, 0.0f, -0.5f * field.Size().y) * metresPerUnit;
        settings.mScale = JPH::Vec3(spacing.x, 1.0f, spacing.y) * metresPerUnit;
        settings.mHeightSamples.resize(size_t{padded} * padded, JPH::HeightFieldShapeConstants::cNoCollisionValue);
        for (uint32_t row = 0; row < side; ++row) {
            for (uint32_t column = 0; column < side; ++column) {
                settings.mHeightSamples[size_t{row} * padded + column] = field.Sample(column, row);
            }
        }
        // In the units of the samples, which Jolt scales afterwards
        settings.mBitsPerSample = settings.CalculateBitsPerSampleForError(kMaxHeightErrorMetres * _placement.unitsPerMeter);
        const JPH::ShapeSettings::ShapeResult result = settings.Create();
        if (result.HasError()) {
            Refuse({}, [&] { return Format("Jolt makes no height field of the terrain: {}: no shape is made", result.GetError().c_str()); });
            return;
        }
        const JPH::Ref<JPH::Shape> shape = result.Get();
        Dress(*shape);
        const JPH::Quat turn = _placement.bodyTurn.Conjugated();
        if (centre == JPH::Vec3::sZero() && turn == JPH::Quat::sIdentity()) {
            _shape = shape.GetPtr();
        } else {
            _shape = new JPH::RotatedTranslatedShape(centre, turn, shape.GetPtr());
        }
    }

    void ColliderShapeBuilder3D::RefuseTerrainSensor() {
        Refuse("sensor", [] { return String("a terrain has no inside, so a sensor of it cannot be told what is in it: no shape is made"); });
    }

    JPH::ShapeRefC CombineShapes3D(Span<const JPH::ShapeRefC> shapes) {
        if (shapes.empty()) {
            return {};
        }
        if (shapes.size() == 1) {
            return shapes.front();
        }
        JPH::MutableCompoundShapeSettings settings;
        for (const JPH::ShapeRefC& shape : shapes) {
            settings.AddShape(JPH::Vec3::sZero(), JPH::Quat::sIdentity(), shape.GetPtr());
        }
        const JPH::ShapeSettings::ShapeResult result = settings.Create();
        return result.IsValid() ? JPH::ShapeRefC(result.Get().GetPtr()) : JPH::ShapeRefC();
    }

}  // namespace BECore
