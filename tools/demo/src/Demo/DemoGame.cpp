#include "DemoGame.h"

#include <BECore/Bindings/BindingData.h>
#include <BECore/Cook/ContentCooker.h>
#include <Demo/DemoNames.h>
#include <Generated/DemoGame.gen.hpp>

namespace BECore::Demo {

    namespace {

        // Strict values, as ReadBindings reads: a release reads the cooked file
        const CookableConfig<BindingsDocument> kBindingsCooker{DemoNames::bindingsConfig, true};

    }  // namespace

    PoolString DemoGame::GetName() const {
        return DemoNames::game;
    }

    PoolString DemoGame::GetSceneName() const {
        return DemoNames::scene;
    }

}  // namespace BECore::Demo
