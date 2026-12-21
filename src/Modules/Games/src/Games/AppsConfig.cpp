#include "AppsConfig.h"

#include <BECore/Cook/ContentCooker.h>
#include <Generated/AppsConfig.gen.hpp>

namespace BECore {

    namespace {

        // Read by `AppManager::Initialize` through the reflection: the cook gives a game's `AppsConfig.xml` the same type.
        const CookableConfig<AppsConfig> kAppsConfig{"AppsConfig"};

    }  // namespace

}  // namespace BECore
