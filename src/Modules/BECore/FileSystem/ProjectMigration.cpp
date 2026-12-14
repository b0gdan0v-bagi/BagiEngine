#include "ProjectMigration.h"

#include <BECore/Config/ContentVersion.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Utils/EngineTools.h>
#include <BECore/Utils/ToolProcess.h>

namespace BECore {

    namespace {

        constexpr StringView kMigrateScript = "tools/migrate/migrate.py";

        /// The exit code of `--check` for files that need a step; 0 is nothing to do, any other one an error
        constexpr int kMigrationPendingExit = 1;

        /// Far past what a big project takes: a tool stopped at a limit leaves the project half rewritten
        constexpr ToolRunLimits kMigrationLimits{.timeoutMs = 10 * 60 * 1000, .maxOutputBytes = 64 * 1024 * 1024};

        String CannotRun(StringView reason, const Path& folder) {
            return Format("this program cannot migrate it ({}). Run where the engine and Python are: python3 <engine>/{} \"{}\"", reason, kMigrateScript, folder.View());
        }

    }  // namespace

    std::expected<void, String> MigrateProjectContent(const FileSystem& fileSystem, const Path& folder, const Path& backup) {
        const Optional<Path> script = FindScriptInRoots(fileSystem.GetContentRoots(), kMigrateScript);
        if (!script) {
            return std::unexpected(CannotRun("it carries no migration tool", folder));
        }
        const String python = EnginePython();
        // A checkout that is newer than the program would otherwise rewrite the project to a version the program cannot read
        const String version = "{}"_format(kContentVersion);

        const Array<StringView, 6> check{python, script->View(), folder.View(), "--content-version", version, "--check"};
        const auto checked = RunTool(check, kMigrationLimits);
        if (!checked) {
            return std::unexpected(CannotRun(checked.error(), folder));
        }
        if (checked->exitCode != 0 && checked->exitCode != kMigrationPendingExit) {
            return std::unexpected(Format("nothing was changed, the migration tool says:\n{}{}", checked->standardError, checked->standardOutput));
        }

        const Array<StringView, 7> run{python, script->View(), folder.View(), "--content-version", version, "--backup", backup.View()};
        const auto migrated = RunTool(run, kMigrationLimits);
        if (!migrated) {
            return std::unexpected(Format("the migration stopped ({}); the originals of the rewritten files are in '{}'", migrated.error(), backup.View()));
        }
        if (migrated->exitCode != 0) {
            return std::unexpected(Format("the migration failed; the originals of the rewritten files are in '{}':\n{}{}", backup.View(), migrated->standardError, migrated->standardOutput));
        }
        LOG_INFO("Project migrated, the originals are in '{}':\n{}", backup.View(), migrated->standardOutput);
        return {};
    }

}  // namespace BECore
