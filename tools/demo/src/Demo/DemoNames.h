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

}  // namespace BECore::Demo
