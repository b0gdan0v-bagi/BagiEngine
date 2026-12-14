#include "ProjectMigration.h"

#include <BECore/Migrate/MigrationRegistry.h>
#include <BECore/Migrate/MigrationRun.h>
#include <BECore/Migrate/Steps/EngineSteps.h>

namespace BECore {

    namespace {

        std::expected<Migrate::MigrationRegistry, String> ProgramRegistry() {
            auto registry = Migrate::MigrationRegistry::Create(Migrate::EngineMigrationSteps(), Migrate::RegisteredMigrationSteps());
            if (!registry) {
                return std::unexpected(Format("nothing was changed, the migration steps of this program are refused: {}", registry.error()));
            }
            return registry;
        }

        std::expected<void, String> DryPass(const Path& folder, const Migrate::MigrationRegistry& registry) {
            const Migrate::MigrationRunReport checked = Migrate::RunMigration(folder, registry, {.check = true});
            if (checked.exitCode == Migrate::kMigrationExitError) {
                return std::unexpected(Format("nothing was changed, the migration says:\n{}{}", checked.errors, checked.output));
            }
            return {};
        }

    }  // namespace

    std::expected<void, String> CheckProjectMigrates(const Path& folder) {
        const auto registry = ProgramRegistry();
        if (!registry) {
            return std::unexpected(registry.error());
        }
        return DryPass(folder, *registry);
    }

    std::expected<void, String> MigrateProjectContent(const Path& folder, const Path& backup) {
        const auto registry = ProgramRegistry();
        if (!registry) {
            return std::unexpected(registry.error());
        }
        if (auto checked = DryPass(folder, *registry); !checked) {
            return checked;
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
