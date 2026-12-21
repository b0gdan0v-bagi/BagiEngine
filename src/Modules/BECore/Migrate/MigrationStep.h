#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>

/// The steps of a content migration and what a step reports with: `CLAUDE.md` of this folder
namespace BECore::Migrate {

    class XmlTextDocument;
    class XmlTextElement;

    /// The track of the engine's steps; a game's steps have tracks of their own
    inline constexpr StringView kEngineTrack = "engine";

    struct MigrationNote {
        uint32_t line = 0;  ///< Of the element in the parsed file; 0 when the note has none
        String text;
    };

    /// What one step says about one file
    class MigrationContext {
    public:
        /// The step changed @p element (nullptr: the note names no element)
        void Report(const XmlTextElement* element, StringView text);
        /// The step cannot change @p element: the file is left as it was
        void Fail(const XmlTextElement* element, StringView reason);
        /// Of a document: the file takes the name @p fileName in its folder. A content file keeps its own, whatever a step says
        void Rename(StringView fileName) {
            _renamedTo = String(fileName);
        }
        [[nodiscard]] Optional<String>& RenamedTo() {
            return _renamedTo;
        }

        [[nodiscard]] Vector<MigrationNote>& Notes() {
            return _notes;
        }
        [[nodiscard]] Vector<MigrationNote>& Failures() {
            return _failures;
        }

    private:
        Vector<MigrationNote> _notes;
        Vector<MigrationNote> _failures;
        Optional<String> _renamedTo;
    };

    using MigrationStepFunction = void (*)(XmlTextDocument& document, MigrationContext& context);
    /// Over a document: an XML file that carries no version, named @p fileName (without its folders)
    using MigrationDocumentFunction = void (*)(XmlTextDocument& document, StringView fileName, MigrationContext& context);

    /// Takes a file of `track` from `fromVersion` to the next version. The views name text that lives as long as the process
    struct MigrationStep {
        uint32_t fromVersion = 0;
        StringView name;
        MigrationStepFunction run = nullptr;
        StringView track = kEngineTrack;
        /// The source file of the step (`__FILE__`); the messages name it without its folders
        StringView origin;
        /**
         * Rewrites the documents the step names. No stamp says whether it already ran over one, so it must change nothing in a
         * file it has rewritten
         */
        MigrationDocumentFunction documents = nullptr;
    };

    /**
     * @brief A static object beside a game's step, which hands the step to RegisteredMigrationSteps()
     *
     * Only for a source compiled into the program that migrates: the linker drops an object of a static library that nothing names.
     */
    class MigrationStepRegistrar {
    public:
        explicit MigrationStepRegistrar(const MigrationStep& step);
    };

    /// The steps of every MigrationStepRegistrar of the program, in no defined order
    [[nodiscard]] Span<const MigrationStep> RegisteredMigrationSteps();

}  // namespace BECore::Migrate
