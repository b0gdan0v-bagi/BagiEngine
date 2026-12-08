#pragma once

#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Types/Types.h>

namespace BECore::Demo {

    /// The names the demo's code shares with config/SceneConfig.xml and the tests.
    struct DemoNames {
        static constexpr auto scene = "DemoScene"_intern;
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

    /// The names of the scene dropdown: shared by its screen document, its component, the game and the tests
    struct DemoSwitcherNames {
        static constexpr auto element = "SceneSwitcher"_intern;
        static constexpr auto sceneVar = "demoScene"_intern;
        static constexpr auto action = "DemoSwitchScene"_intern;
    };

}  // namespace BECore::Demo
