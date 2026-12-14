#include "EngineSteps.h"

#include <BECore/Migrate/Steps/StepFunctions.h>

namespace BECore::Migrate {

    namespace {

        constexpr MigrationStep kEngineSteps[] = {
            {1, "ui-button-to-components", &MigrateUIButtons, kEngineTrack, "S0001UIButtonToComponents.cpp"},
            {2, "ui-group-children-to-components", &MigrateUIGroupChildren, kEngineTrack, "S0002UIGroupChildrenToComponents.cpp"},
            {3, "ui-toggle-slider-to-components", &MigrateUITogglesAndSliders, kEngineTrack, "S0003UIToggleSliderToComponents.cpp"},
            {4, "ui-text-image-dropdown-to-components", &MigrateUITextsAndImages, kEngineTrack, "S0004UITextImageDropdownToComponents.cpp"},
        };

    }  // namespace

    Span<const MigrationStep> EngineMigrationSteps() {
        return kEngineSteps;
    }

}  // namespace BECore::Migrate
