#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>

namespace BECore {

    /// `<defaultGame name="..."/>` of config/GamesConfig.xml: the game AppManager::Initialize() activates.
    struct DefaultGameConfig {
        BE_CLASS(DefaultGameConfig)

        BE_REFLECT_FIELD PoolString _name;  ///< GetName() of an IApp; empty: the first registered game
    };

    /// The root of config/GamesConfig.xml, read through the reflection by AppManager::Initialize().
    /// The file is optional, and a missing `defaultGame` leaves the name empty.
    struct GamesConfig {
        BE_CLASS(GamesConfig)

        BE_REFLECT_FIELD DefaultGameConfig _defaultGame;
    };

}  // namespace BECore
