#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Physics/Components/ColliderComponent.h>

namespace BECore {

    /**
     * @brief The ground of the TerrainComponent of its node as a solid height field, which only a 3D world has
     *
     * The shape is the terrain as it is drawn (`Terrain/CLAUDE.md`, "Collider"): the same samples at the same place, strips carved, not turned or
     * scaled by any node, so `offset` is not read and `density` does not apply. It takes a **Static** body only, cannot be a `sensor`, and is made
     * anew at the step after the terrain changed. A disabled terrain, or one that has no ground, gives no shape.
     */
    class TerrainColliderComponent : public ColliderComponent {
        BE_CLASS(TerrainColliderComponent, ICON = mountain, CATEGORY = physics)
    public:
        TerrainColliderComponent() = default;
        ~TerrainColliderComponent() override = default;

        [[nodiscard]] const TerrainComponent* FindTerrain(const SceneNode& node) const override;
        [[nodiscard]] bool IsThreeDimensionalOnly() const override {
            return true;
        }

        void BuildShape(ColliderShapeBuilder& builder) const override;
        void BuildShape(ColliderShapeBuilder3D& builder) const override;
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;
    };

}  // namespace BECore
