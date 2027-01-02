#include "TerrainColliderComponent.h"

#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <Generated/TerrainColliderComponent.gen.hpp>
#include <Physics/Internal/ColliderShapeBuilder.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Jolt/ColliderShapeBuilder3D.h>
#include <Physics/Jolt/TerrainShape3D.h>

namespace BECore {

    TerrainColliderComponent::TerrainColliderComponent() = default;
    TerrainColliderComponent::~TerrainColliderComponent() = default;

    bool TerrainColliderComponent::PrepareAttach(Scene& scene, const SceneNode& node, const Mat4& world) {
        const IntrusivePtr<TerrainComponent> terrain = node.GetComponent<TerrainComponent>();
        if (!terrain || !terrain->IsEnabled() || !IsEnabled() || IsSensor() || FindWorldKind(&scene) != PhysicsWorldKind::ThreeD) {
            _ahead.Reset();
            return true;
        }
        // Asked here too: no heights mean "not yet" as well as "none to come", and only its answer tells which
        const bool isGroundReady = terrain->PrepareAttach(scene, node, world);
        const IntrusivePtr<const TerrainHeights> heights = terrain->FindHeightsAhead();
        if (!heights) {
            _ahead.Reset();
            return isGroundReady;
        }
        const float unitsPerMeter = FindUnitsPerMeter(&scene);
        if (!_ahead || !_ahead->IsOf(heights, unitsPerMeter)) {
            _ahead = TerrainShapeBuild3D::Start(heights, unitsPerMeter);
        }
        return _ahead->IsDone();
    }

    IntrusivePtr<TerrainShapeBuild3D> TerrainColliderComponent::TakeTerrainAhead() {
        return std::move(_ahead);
    }

    const TerrainComponent* TerrainColliderComponent::FindTerrain(const SceneNode& node) const {
        return node.GetComponent<TerrainComponent>().Get();
    }

    void TerrainColliderComponent::BuildShape(ColliderShapeBuilder& builder) const {
        builder.RefuseThreeDimensional();
    }

    void TerrainColliderComponent::BuildShape(ColliderShapeBuilder3D& builder) const {
        if (IsSensor()) {
            builder.RefuseTerrainSensor();
            return;
        }
        builder.AddHeightField(FindTerrain(GetNode()));
    }

    void TerrainColliderComponent::ReportProblems(const SceneNode& node, ComponentProblems& problems) const {
        ColliderComponent::ReportProblems(node, problems);
        // Set means other than the value a new collider starts with
        const TerrainColliderComponent untouched;
        if (GetDensity() != untouched.GetDensity()) {
            problems.Add(ContentSeverity::Warning, "density", "'density' does not apply to a terrain, which has no mass");
        }
        if (GetOffset() != untouched.GetOffset()) {
            problems.Add(ContentSeverity::Warning, "offset", "'offset' is not read: the collider of a terrain stands where the ground is drawn");
        }
    }

}  // namespace BECore
