#pragma once

#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Stress/StressSettings.h>

namespace BECore::Stress {

    /// The names the stress game and its tests share; the scenes are those of config/SceneConfig.xml.
    struct StressNames {
        static constexpr auto sprites = "StressSprites"_intern;
        static constexpr auto entities = "StressEntities"_intern;
        static constexpr auto ui = "StressUi"_intern;
        static constexpr auto cube = "StressCube"_intern;
        static constexpr auto physics = "StressPhysics"_intern;
        static constexpr auto cubes = "StressCubes"_intern;
        static constexpr auto crowd = "StressCrowd"_intern;
        static constexpr auto physics3d = "StressPhysics3D"_intern;
        static constexpr auto vegetation = "StressVegetation"_intern;
        static constexpr auto terrain = "StressTerrain"_intern;
        static constexpr auto ride = "StressRide"_intern;
        static constexpr auto rmlui = "StressRmlUi"_intern;
        static constexpr auto game = "Stress"_intern;
        static constexpr auto objectsCounter = "Stress objects"_intern;
    };

    /// The node names both physics stages (2D and 3D) give their parts
    struct StressPhysicsNodeNames {
        static constexpr auto box = "Box"_intern;
        static constexpr auto picture = "Picture"_intern;  ///< The child of a body that draws it
        static constexpr auto shelf = "Shelf"_intern;
        static constexpr auto front = "Front"_intern;  ///< The wall of the 3D box on the side of the camera
    };

    /// The scene that shows @p scene (a scene of tools/stress/config/SceneConfig.xml)
    inline PoolString SceneNameOf(StressScene scene) {
        switch (scene) {
            case StressScene::Sprites:
                return StressNames::sprites;
            case StressScene::Entities:
                return StressNames::entities;
            case StressScene::Ui:
                return StressNames::ui;
            case StressScene::Cube:
                return StressNames::cube;
            case StressScene::Physics:
                return StressNames::physics;
            case StressScene::Cubes:
                return StressNames::cubes;
            case StressScene::Crowd:
                return StressNames::crowd;
            case StressScene::Physics3D:
                return StressNames::physics3d;
            case StressScene::Vegetation:
                return StressNames::vegetation;
            case StressScene::Terrain:
                return StressNames::terrain;
            case StressScene::Ride:
                return StressNames::ride;
#ifdef STRESS_WITH_RMLUI
            case StressScene::RmlUi:
                return StressNames::rmlui;
#endif
        }
        return StressNames::sprites;
    }

    /// The kind of the stress scene called @p name, the reverse of SceneNameOf(); empty for a scene that is not a stress one
    inline Optional<StressScene> SceneOfName(PoolString name) {
        for (const StressScene scene : EnumUtils<StressScene>::Values()) {
            if (SceneNameOf(scene) == name) {
                return scene;
            }
        }
        return {};
    }

}  // namespace BECore::Stress
