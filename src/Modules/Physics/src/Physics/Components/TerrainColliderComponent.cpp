#include "TerrainColliderComponent.h"

#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <Generated/TerrainColliderComponent.gen.hpp>
#include <Physics/Internal/ColliderShapeBuilder.h>
#include <Physics/Jolt/ColliderShapeBuilder3D.h>

namespace BECore {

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
