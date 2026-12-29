#pragma once

#include <BECore/Migrate/MigrationStep.h>
#include <BECore/Types/Types.h>

/// What a migration does to the text of one file, in memory: `CLAUDE.md` of this folder
namespace BECore::Migrate {

    class MigrationRegistry;

    /// A step that ran over a file and what it changed
    struct MigrationApplied {
        MigrationStep step;
        Vector<MigrationNote> notes;
    };

    /// Why a step could not change a file
    struct MigrationFailure {
        MigrationStep step;
        MigrationNote note;
    };

    /// What came of one file
    struct MigrationFileResult {
        String rel;  ///< Names the file in the messages
        Vector<MigrationApplied> applied;
        Vector<MigrationFailure> failures;
        /// The file could not be parsed or versioned: the line for the user, the file named
        Optional<String> error;
        /// The text to write: only of a file that came through and changes, or takes another name
        Optional<String> after;
        /// The name the file takes in its folder, when a step renames it
        Optional<String> renamedTo;
        /// Of a project manifest: what its stamp changes, for the report
        Optional<String> manifestStamp;

        [[nodiscard]] bool Ok() const {
            return !error && failures.empty();
        }
    };

    /**
     * @brief Runs the steps the content file @p bytes still needs, track by track, and stamps the versions it reached
     *
     * The first step that fails ends the run over the file, which then has no new text.
     */
    [[nodiscard]] MigrationFileResult ProcessContentFile(StringView rel, StringView bytes, const MigrationRegistry& registry);

    /**
     * @brief Runs `documents` of every step of every track over a file that carries no version, and stamps nothing
     *
     * `applied` holds the steps that changed, renamed or reported something; `after` is there only when the text or the name
     * changes. A later step sees the new name. The first step that fails ends the run over the file, which then has no new text.
     */
    [[nodiscard]] MigrationFileResult ProcessDocumentFile(StringView rel, StringView bytes, const MigrationRegistry& registry);

    /**
     * @brief The stamp of a project manifest, which no step edits
     *
     * None for a document that is no manifest, and for one that does not parse and so cannot say which it is (the engine reports
     * it). Bytes over the size limit of an XML document are an error all the same: the engine refuses such a manifest. Whether
     * the project's content files came through, and so whether to write the stamp, is the caller's to check.
     */
    [[nodiscard]] Optional<MigrationFileResult> ProcessManifest(StringView rel, StringView bytes, const MigrationRegistry& registry);

}  // namespace BECore::Migrate
