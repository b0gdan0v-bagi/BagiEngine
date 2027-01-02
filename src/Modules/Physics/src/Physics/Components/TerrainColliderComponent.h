#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <Physics/Components/ColliderComponent.h>

namespace BECore {

    /**
     * @brief The ground of the TerrainComponent of its node as a solid height field, which only a 3D world has
     *
     * The shape is the terrain as it is drawn (`Terrain/CLAUDE.md`, "Collider"): the same samples at the same place, strips carved, not turned or
     * scaled by any node, so `offset` is not read and `density` does not apply. It takes a **Static** body only, cannot be a `sensor`, and is made
     * anew at the step after the terrain changed. A disabled terrain, or one that has no ground, gives no shape. PrepareAttach() has the shape made
     * before the tile goes in, for its first step to take.
     */
    class TerrainColliderComponent : public ColliderComponent {
        BE_CLASS(TerrainColliderComponent, ICON = mountain, CATEGORY = physics)
    public:
        TerrainColliderComponent();
        ~TerrainColliderComponent() override;

        /// The shape of the ground that the terrain of @p node gets ready, in a scene with a 3D world
        bool PrepareAttach(Scene& scene, const SceneNode& node, const Mat4& world) override;

        [[nodiscard]] const TerrainComponent* FindTerrain(const SceneNode& node) const override;
        [[nodiscard]] IntrusivePtr<TerrainShapeBuild3D> TakeTerrainAhead() override;
        [[nodiscard]] bool IsThreeDimensionalOnly() const override {
            return true;
        }

        void BuildShape(ColliderShapeBuilder& builder) const override;
        void BuildShape(ColliderShapeBuilder3D& builder) const override;
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;

        /// What TakeTerrainAhead() would hand over
        BE_CPP_ONLY("engine: the tests of what a step takes") [[nodiscard]] const IntrusivePtr<TerrainShapeBuild3D>& GetTerrainAhead() const {
            return _ahead;
        }

    private:
        IntrusivePtr<TerrainShapeBuild3D> _ahead;  // from PrepareAttach() to the first step that makes the shape
    };

}  // namespace BECore
