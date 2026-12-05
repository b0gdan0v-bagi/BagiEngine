#include "DemoGame.h"

#include <BECore/Application/CommandLine.h>
#include <BECore/Bindings/BindingData.h>
#include <BECore/Cook/ContentCooker.h>
#include <BECore/GameManager/CoreManager.h>
#include <Demo/DemoNames.h>
#include <Generated/DemoGame.gen.hpp>

namespace BECore::Demo {

    namespace {

        // Strict values, as ReadBindings reads: a release reads the cooked file
        const CookableConfig<BindingsDocument> kBindingsCooker{DemoNames::bindingsConfig, true};
        const CookableConfig<BindingsDocument> kBoardBindingsCooker{DemoBoardNames::bindingsConfig, true};

    }  // namespace

    PoolString DemoGame::GetName() const {
        return DemoNames::game;
    }

    PoolString DemoGame::GetSceneName() const {
        return CoreManager::GetCommandLine().HasFlag(DemoBoardNames::flag) ? PoolString(DemoBoardNames::scene) : PoolString(DemoNames::scene);
    }

}  // namespace BECore::Demo
