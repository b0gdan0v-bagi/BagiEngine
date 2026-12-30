#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>

/// A migration over the content files and documents of a folder: `CLAUDE.md` of this folder
namespace BECore::Migrate {

    class MigrationRegistry;

    /// Every file is current, or was written
    inline constexpr int kMigrationExitOk = 0;
    /// A check found a file that needs a step
    inline constexpr int kMigrationExitPending = 1;
    /// A file that cannot be migrated or written, or a run that could not start
    inline constexpr int kMigrationExitError = 2;

    /// In a backup folder below the root: the scan of a later run does not enter a folder that holds it
    inline constexpr StringView kMigrationBackupMarker = ".bagi-migration-backup";

    struct MigrationRunOptions {
        /// Writes no source file and says which files need a step
        bool check = false;
        /// Before a file is rewritten its original is copied to `<backup>/<path below the root>`; a file that cannot be copied is left
        Optional<Path> backup;
        /// The new text goes to `<out>/<path below the root>` and no source file is written
        Optional<Path> out;
    };

    /// What a run says. It prints nothing itself
    struct MigrationRunReport {
        String output;  ///< The report, each line ended by a line feed
        String errors;  ///< What failed, each line ended by a line feed
        int exitCode = kMigrationExitOk;
    };

    /**
     * @brief Migrates the content files, the documents and the project manifests below @p root
     *
     * A content file is an `*.xml` with a `config` folder in its path whose root element IsContentRoot() takes; a document is
     * one there with a root a step rewrites that carries no version. Outside `config`
     * the scan leaves out build folders, what belongs to other tools, the originals a migration kept and, at the root, an engine
     * submodule; it also leaves out the backup and output folders of the run and, outside `config`, a folder that holds
     * kMigrationBackupMarker. A run is refused (kMigrationExitError, nothing written) when its backup or output folder is a `config`
     * folder below the root or in one, since the content there would be left out in silence.
     * A run that writes, with a backup folder below the root that the scan would search, marks that folder before the first write, and
     * is refused (kMigrationExitError, nothing written) when the folder is in a `config` folder or holds files and no marker.
     * Every file is processed in memory before one is written; documents are written first, then content files, manifests last. A
     * file is written only when every step of it succeeded, a manifest only when the content files and documents below it did, and
     * no content file is rewritten in place when a document failed. A manifest, and an `*.xml` or a folder of a `config` folder, that
     * cannot be read fails. A renamed document is written under its new name and the old file removed, unless that name is taken by
     * anything but a copy of the new text, which a run that stopped left.
     */
    [[nodiscard]] MigrationRunReport RunMigration(const Path& root, const MigrationRegistry& registry, const MigrationRunOptions& options = {});

}  // namespace BECore::Migrate
