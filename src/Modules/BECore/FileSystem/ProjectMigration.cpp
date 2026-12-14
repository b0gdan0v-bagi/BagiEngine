#include "ProjectMigration.h"

#include <BECore/Migrate/MigrationRegistry.h>
#include <BECore/Migrate/MigrationRun.h>
#include <BECore/Migrate/Steps/EngineSteps.h>

namespace BECore {

    std::expected<void, String> MigrateProjectContent(const Path& folder, const Path& backup) {
        const auto registry = Migrate::MigrationRegistry::Create(Migrate::EngineMigrationSteps(), Migrate::RegisteredMigrationSteps());
        if (!registry) {
            return std::unexpected(Format("nothing was changed, the migration steps of this program are refused: {}", registry.error()));
        }

        const Migrate::MigrationRunReport checked = Migrate::RunMigration(folder, *registry, {.check = true});
        if (checked.exitCode == Migrate::kMigrationExitError) {
            return std::unexpected(Format("nothing was changed, the migration says:\n{}{}", checked.errors, checked.output));
        }

        const Migrate::MigrationRunReport migrated = Migrate::RunMigration(folder, *registry, {.backup = backup});
        if (migrated.exitCode != Migrate::kMigrationExitOk) {
            return std::unexpected(Format("the migration failed; the originals of the rewritten files are in '{}':\n{}{}", backup.View(), migrated.errors, migrated.output));
        }
        // One entry, cut by the logger: no sink runs yet, and a line per file would take the ring from the other start-up lines
        LOG_INFO("Project migrated, the originals are in '{}':\n{}", backup.View(), migrated.output);
        return {};
    }

}  // namespace BECore
