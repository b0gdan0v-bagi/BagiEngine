#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>

namespace BECore {

    /// `<defaultApp name="..."/>` of config/AppsConfig.xml: the app AppManager::Initialize() activates.
    struct DefaultAppConfig {
        BE_CLASS(DefaultAppConfig)

        BE_REFLECT_FIELD PoolString _name;  ///< GetName() of an IApp; empty: the first registered app
    };

    /// The root of config/AppsConfig.xml, read through the reflection by AppManager::Initialize().
    /// The file is optional, and a missing `defaultApp` leaves the name empty.
    struct AppsConfig {
        BE_CLASS(AppsConfig)

        BE_REFLECT_FIELD DefaultAppConfig _defaultApp;
    };

}  // namespace BECore
