#include "EngineSteps.h"

#include <BECore/Migrate/Steps/StepFunctions.h>

namespace BECore::Migrate {

    namespace {

        constexpr MigrationStep kEngineSteps[] = {
            {1, "ui-button-to-components", &MigrateUIButtons, kEngineTrack, "S0001UIButtonToComponents.cpp"},
            {2, "ui-group-children-to-components", &MigrateUIGroupChildren, kEngineTrack, "S0002UIGroupChildrenToComponents.cpp"},
        };

    }  // namespace

    Span<const MigrationStep> EngineMigrationSteps() {
        return kEngineSteps;
    }

}  // namespace BECore::Migrate
