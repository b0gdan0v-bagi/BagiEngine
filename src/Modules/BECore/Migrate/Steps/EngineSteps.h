#pragma once

#include <BECore/Migrate/MigrationStep.h>
#include <BECore/Types/Types.h>

namespace BECore::Migrate {

    /// Every step of the engine's track. Each is named here and none registers itself: the linker would drop it from the library
    [[nodiscard]] Span<const MigrationStep> EngineMigrationSteps();

}  // namespace BECore::Migrate
