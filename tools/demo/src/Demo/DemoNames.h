#pragma once

#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Types/Types.h>
#include <Stress/StressNames.h>

namespace BECore::Demo {

    /// The names the demo's code shares with config/SceneConfig.xml and the tests.
    struct DemoNames {
        static constexpr auto scene = "DemoScene"_intern;
        static constexpr StringView catalogFlag = "--catalog";
        /// `--telemetry=<folder>` opens the telemetry channel on that folder
        static constexpr StringView telemetryFlag = "--telemetry";
        static constexpr auto game = "Demo"_intern;
        static constexpr auto animateVar = "demoAnimate"_intern;
        static constexpr auto emissionVar = "demoEmission"_intern;
        static constexpr auto nameVar = "demoName"_intern;
        static constexpr auto animateAction = "DemoAnimate"_intern;
        static constexpr auto emissionAction = "DemoEmission"_intern;
        static constexpr auto burstAction = "DemoBurst"_intern;
        static constexpr StringView bindingsConfig = "DemoBindings";
        // The tour (config/DemoTutorial.xml): its config, its id, what it asks of the host and the switch of the executable that starts it
        static constexpr StringView tutorialConfig = "DemoTutorial";
        static constexpr StringView tour = "demoTour";
        static constexpr StringView viewLevel = "view";
        static constexpr auto tweensOnSituation = "tweensOn"_intern;
        static constexpr auto fountainRect = "fountain"_intern;
        static constexpr StringView tutorialFlag = "--tutorial";
        // The values of animateVar and of its action: the defaults of a UIToggleComponent
        static constexpr StringView on = "true";
        static constexpr StringView off = "false";
    };

    /// The names of the showcase scene (config/SceneConfig.xml), the one the demo is made to look good with
    struct DemoShowcaseNames {
        static constexpr auto scene = "DemoShowcase"_intern;
        /// The event of an AnimatorComponent at which its player takes the hookah's hose (DemoHoseHandOverComponent)
        static constexpr auto takeHoseEvent = "takeHose"_intern;
    };

    /// The names of the board scene: shared by the command line, its content, its component and the tests
    struct DemoBoardNames {
        static constexpr auto scene = "BoardScene"_intern;
        static constexpr StringView flag = "--board";
        static constexpr StringView bindingsConfig = "DemoBoardBindings";
        static constexpr auto stepAction = "DemoBoardStep"_intern;
        static constexpr auto resetAction = "DemoBoardReset"_intern;
        // The nodes of the zones
        static constexpr auto wallZone = "Wall"_intern;
        static constexpr auto handZone = "Hand"_intern;
        static constexpr auto nearDiscardZone = "DiscardNear"_intern;
        static constexpr auto farDiscardZone = "DiscardFar"_intern;
        static constexpr auto farSeatZone = "FarSeat"_intern;  // holds nothing: where the tiles of the hidden hand come from
        static constexpr auto squaresZone = "Squares"_intern;
        static constexpr auto ringZone = "Ring"_intern;
        // The node files of the items that are no tiles
        static constexpr auto piecePrefab = "nodes/DemoPiece"_intern;
        static constexpr auto chipPrefab = "nodes/DemoChip"_intern;
        static constexpr auto selectedState = "selected"_intern;
        static constexpr auto dangerState = "danger"_intern;
        // Faces: the sprite of an item is the prefix of its prefab followed by one of these
        static constexpr auto gem = "Gem"_intern;
        static constexpr auto star = "Star"_intern;
        static constexpr auto arrow = "Arrow"_intern;
        static constexpr auto crate = "Crate"_intern;
        static constexpr auto orb = "Orb"_intern;
        static constexpr auto ring = "Ring"_intern;
    };

    /// The names of the physics scene: shared by the command line, its content and the tests
    struct DemoPhysicsNames {
        static constexpr auto scene = "DemoPhysics"_intern;
        static constexpr StringView flag = "--physics";
        static constexpr auto portionAction = "DemoPhysicsPortion"_intern;
        // The node file of a ball
        static constexpr auto ballPrefab = "nodes/DemoBall"_intern;
    };

    /// The names of the 3D physics scene: shared by the command line, its content and the tests
    struct DemoPhysics3DNames {
        static constexpr auto scene = "DemoPhysics3D"_intern;
        static constexpr StringView flag = "--physics3d";
        static constexpr auto portionAction = "DemoPhysics3DPortion"_intern;
        // The node files of what the field pours
        static constexpr auto ballPrefab = "nodes/DemoBall3D"_intern;
        static constexpr auto cratePrefab = "nodes/DemoCrate3D"_intern;
        static constexpr auto pillPrefab = "nodes/DemoPill3D"_intern;
        static constexpr auto crystalPrefab = "nodes/DemoCrystal3D"_intern;
    };

    /// The names of the meadow scene: shared by the command line, its content, its component and the tests
    struct DemoMeadowNames {
        static constexpr auto scene = "DemoMeadow"_intern;
        static constexpr StringView flag = "--meadow";
        static constexpr auto windAction = "DemoMeadowWind"_intern;
        static constexpr auto densityAction = "DemoMeadowDensity"_intern;
        static constexpr auto distanceAction = "DemoMeadowDistance"_intern;
        static constexpr auto windVar = "demoMeadowWind"_intern;
        static constexpr auto densityVar = "demoMeadowDensity"_intern;
        static constexpr auto distanceVar = "demoMeadowDistance"_intern;
    };

    /// The names of the terrain scene: shared by the command line, its content and the tests
    struct DemoTerrainNames {
        static constexpr auto scene = "DemoTerrain"_intern;
        static constexpr StringView flag = "--terrain";
    };

    /// The names of the scene dropdown: shared by its screen document, its component, the game and the tests
    struct DemoSwitcherNames {
        static constexpr auto element = "SceneSwitcher"_intern;
        static constexpr auto sceneVar = "demoScene"_intern;
        static constexpr auto action = "DemoSwitchScene"_intern;
    };

    /// A stress scene of config/SceneConfig.xml (a copy of the one of BagiStress): the count its StressStateComponent starts with and the most the panel's slider and the control API allow.
    /// A scene that is not `counted` (it shows one object) has no count anywhere: no panel plate, no `count` or `set_count` in the control API, and DemoGame answers none
    struct DemoStressScene {
        StringView scene;
        uint32_t count;
        uint32_t cap;
        bool counted = true;
        /// The scene is in the file of every build but shows only where the RmlUi host exists (see DemoStressNames::IsOffered)
        bool needsRmlUi = false;
    };

    /// The stress scenes of the demo; `count` is the `count` of the StressStateComponent in each (a test holds the two together). Small, so a Debug frame stays fast
    struct DemoStressNames {
        static constexpr DemoStressScene scenes[] = {
            {Stress::StressNames::sprites.View(), 300, 3000},        // sprites
            {Stress::StressNames::entities.View(), 300, 3000},       // nodes and tweens
            {Stress::StressNames::ui.View(), 60, 600},               // labels
            {Stress::StressNames::physics.View(), 100, 600},         // balls
            {Stress::StressNames::cube.View(), 1, 1, false},         // one cube: no count
            {Stress::StressNames::cubes.View(), 200, 2000},          // instances of one mesh
            {Stress::StressNames::crowd.View(), 12, 100},            // animated characters
            {Stress::StressNames::physics3d.View(), 100, 600},       // objects in a box in 3D
            {Stress::StressNames::vegetation.View(), 2000, 20000},   // plants of a field
            {Stress::StressNames::terrain.View(), 16, 144},          // tiles of land
            {Stress::StressNames::ride.View(), 36, 256},             // tiles of a streamed world
            {Stress::StressNames::rmlui.View(), 8, 60, true, true},  // documents, each its own RmlUi context
        };
        static constexpr auto countVar = "demoStressCount"_intern;
        static constexpr auto countAction = "DemoStressCount"_intern;
        static constexpr auto countElement = "StressCount"_intern;
        static constexpr auto stateNode = "StressState"_intern;

        /// The row of the scene called @p name, null for a scene that is not a stress one of the demo
        static const DemoStressScene* Find(PoolString name) {
            for (const DemoStressScene& row : scenes) {
                if (row.scene == name.ToStringView()) {
                    return &row;
                }
            }
            return nullptr;
        }

        /// Whether the build has the RmlUi host the scene `StressRmlUi` needs (StressModule defines STRESS_WITH_RMLUI for its users)
#ifdef STRESS_WITH_RMLUI
        static constexpr bool hasRmlUiHost = true;
#else
        static constexpr bool hasRmlUiHost = false;
#endif

        /// Whether this build offers @p scene (the dropdown, `get_state.scenes`, `switch_scene`): every scene that is no stress row, and a stress row
        /// except one that needs the RmlUi host in a build that has none. The file lists all of them in every build, so a game has one content file
        static bool IsOffered(PoolString scene) {
            const DemoStressScene* const row = Find(scene);
            return row == nullptr || !row->needsRmlUi || hasRmlUiHost;
        }
    };

}  // namespace BECore::Demo
