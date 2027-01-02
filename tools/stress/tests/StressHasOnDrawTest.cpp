#include <BECore/Scene/SceneNode.h>
#include <Stress/Components/StressCubeComponent.h>
#include <Stress/Components/StressCubesComponent.h>
#include <Stress/Components/StressEntitiesComponent.h>
#include <Stress/Components/StressLifeComponent.h>
#include <Stress/Components/StressPhysicsComponent.h>
#include <Stress/Components/StressRideComponent.h>
#include <Stress/Components/StressRunComponent.h>
#include <Stress/Components/StressShapeComponent.h>
#include <Stress/Components/StressSpritesComponent.h>
#include <Stress/Components/StressTerrainComponent.h>
#include <Stress/Components/StressUiComponent.h>
#include <Stress/Components/StressVegetationComponent.h>
#include <gtest/gtest.h>

#ifdef STRESS_WITH_RMLUI
#include <Stress/RmlUi/StressRmlUiComponent.h>
#endif

namespace BECore::Stress::Tests {

    TEST(StressHasOnDrawTest, TheShapeOfAMixedFieldAndTheCubesDrawThemselves) {
        EXPECT_TRUE(StressShapeComponent().HasOnDraw());
        EXPECT_TRUE(StressCubesComponent().HasOnDraw());
    }

    /// Components that never draw stay out of the scene's draw list
    TEST(StressHasOnDrawTest, TheSceneComponentsDrawNothingThemselves) {
        EXPECT_FALSE(StressCubeComponent().HasOnDraw());
        EXPECT_FALSE(StressEntitiesComponent().HasOnDraw());
        EXPECT_FALSE(StressSpritesComponent().HasOnDraw());
        EXPECT_FALSE(StressLifeComponent().HasOnDraw());
        EXPECT_FALSE(StressPhysicsComponent().HasOnDraw());
        EXPECT_FALSE(StressUiComponent().HasOnDraw());
        EXPECT_FALSE(StressRunComponent().HasOnDraw());
        EXPECT_FALSE(StressVegetationComponent().HasOnDraw());
        EXPECT_FALSE(StressTerrainComponent().HasOnDraw());
        EXPECT_FALSE(StressRideComponent().HasOnDraw());
#ifdef STRESS_WITH_RMLUI
        EXPECT_FALSE(StressRmlUiComponent().HasOnDraw());
#endif
    }

}  // namespace BECore::Stress::Tests
