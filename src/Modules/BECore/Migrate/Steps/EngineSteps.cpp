#include "EngineSteps.h"

#include <BECore/Migrate/Steps/StepFunctions.h>

namespace BECore::Migrate {

    namespace {

        constexpr MigrationStep kEngineSteps[] = {
            {1, "ui-button-to-components", &MigrateUIButtons, kEngineTrack, "S0001UIButtonToComponents.cpp"},
            {2, "ui-group-children-to-components", &MigrateUIGroupChildren, kEngineTrack, "S0002UIGroupChildrenToComponents.cpp"},
            {3, "ui-toggle-slider-to-components", &MigrateUITogglesAndSliders, kEngineTrack, "S0003UIToggleSliderToComponents.cpp"},
            {4, "ui-text-image-dropdown-to-components", &MigrateUITextsAndImages, kEngineTrack, "S0004UITextImageDropdownToComponents.cpp"},
            {5, "scene-component-enabled", &MigrateComponentEnabled, kEngineTrack, "S0005ComponentEnabled.cpp"},
            {6, "transform-3d", &MigrateTransform3D, kEngineTrack, "S0006Transform3D.cpp"},
            {7, "node-override-patches", &MigrateNodeOverridePatches, kEngineTrack, "S0007NodeOverridePatches.cpp"},
            {8, "app-and-play-names", &MigrateAppNames, kEngineTrack, "S0008AppNames.cpp", &MigrateAppNameDocuments},
        };

    }  // namespace

    Span<const MigrationStep> EngineMigrationSteps() {
        return kEngineSteps;
    }

}  // namespace BECore::Migrate
